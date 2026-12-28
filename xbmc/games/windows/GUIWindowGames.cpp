/*
 *  Copyright (C) 2012-2020 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "GUIWindowGames.h"

#include "FileItem.h"
#include "FileItemList.h"
#include "GUIPassword.h"
#include "ServiceBroker.h"
#include "URL.h"
#include "Util.h"
#include "addons/gui/GUIDialogAddonInfo.h"
#include "dialogs/GUIDialogContextMenu.h"
#include "dialogs/GUIDialogMediaSource.h"
#include "dialogs/GUIDialogProgress.h"
#include "dialogs/GUIDialogSelect.h"
#include "dialogs/GUIDialogSmartPlaylistEditor.h"
#include "dialogs/GUIDialogYesNo.h"
#include "filesystem/AddonsDirectory.h"
#include "filesystem/Directory.h"
#include "filesystem/FileDirectoryFactory.h"
#include "filesystem/GameDatabaseDirectory.h"
#include "games/ContextMenus.h"
#include "games/GameServices.h"
#include "games/GameSettings.h"
#include "games/GameUtils.h"
#include "games/database/GameDatabase.h"
#include "games/dialogs/GUIDialogGameContentSettings.h"
#include "games/dialogs/GUIDialogGameInfo.h"
#include "games/library/GameLibraryQueue.h"
#include "games/library/GameNameParser.h"
#include "games/tags/GameInfoTag.h"
#include "guilib/GUIComponent.h"
#include "guilib/GUIWindowManager.h"
#include "guilib/WindowIDs.h"
#include "input/actions/ActionIDs.h"
#include "interfaces/AnnouncementEvents.h"
#include "interfaces/AnnouncementManager.h"
#include "media/MediaLockState.h"
#include "messaging/ApplicationMessenger.h"
#include "messaging/helpers/DialogOKHelper.h"
#include "playlists/PlayListFileItemClassify.h"
#include "playlists/PlayListTypes.h"
#include "resources/LocalizeStrings.h"
#include "resources/ResourcesComponent.h"
#include "settings/MediaSourceSettings.h"
#include "settings/Settings.h"
#include "settings/SettingsComponent.h"
#include "utils/MemUtils.h"
#include "utils/StringUtils.h"
#include "utils/URIUtils.h"
#include "utils/Variant.h"

#include <algorithm>

using namespace KODI;

namespace
{
// The values the games library select-action setting stores, which are Kodi's
// own action ids so the setting reads the same as the video one
} // namespace
using namespace GAME;
using KODI::MEDIA::MediaSection;

#define CONTROL_BTNVIEWASICONS 2
#define CONTROL_BTNSORTBY 3
#define CONTROL_BTNSORTASC 4

namespace
{
// "Legend of Zelda, The - A Link to the Past (USA, Europe).sfc" is "The Legend of
// Zelda - A Link to the Past", released in the USA and Europe
void SetInfoFromFileName(CGameInfoTag& tag, const std::string& path)
{
  const ParsedGameName name = CGameNameParser::ParsePath(path);
  if (name.displayTitle.empty())
    return;

  tag.SetTitle(name.displayTitle);
  if (name.year > 0)
    tag.SetYear(static_cast<unsigned int>(name.year));
  tag.SetPublisher(name.publisher);

  std::vector<std::string> regions;
  for (const GameRegion& region : name.regions)
    regions.emplace_back(CGameNameParser::RegionName(region));
  tag.SetRegion(StringUtils::Join(regions, ", "));
}
} // namespace

CGUIWindowGames::CGUIWindowGames() : CGUIMediaWindow(WINDOW_GAMES, "MyGames.xml")
{
}

bool CGUIWindowGames::OnMessage(CGUIMessage& message)
{
  switch (message.GetMessage())
  {
    case GUI_MSG_WINDOW_DEINIT:
    {
      if (m_thumbLoader.IsLoading())
        m_thumbLoader.StopThread();

      // Listing a full library takes hundreds of megabytes, which the allocator
      // keeps after the listing is gone instead of returning it to the system
      const bool isLarge = m_vecItems->Size() > 5000;
      const bool handled = CGUIMediaWindow::OnMessage(message);
      if (isLarge)
        KODI::MEMORY::TrimHeap();
      return handled;
    }
    case GUI_MSG_WINDOW_INIT:
    {
      m_rootDir.AllowNonLocalSources(true);

      // Is this the first time the window is opened?
      const std::string& destination = message.GetStringParam();
      if (StringUtils::EqualsNoCase(destination, "files"))
      {
        message.SetStringParam("sources://games/");
      }
      else if (StringUtils::EqualsNoCase(destination, "library"))
      {
        message.SetStringParam("gamedb://platforms/");
      }
      else if (m_vecItems->GetPath() == "?" && destination.empty())
      {
        // The library, once it has anything in it; the files otherwise
        CGameDatabase db;
        if (db.Open() && db.HasContent())
          message.SetStringParam("gamedb://platforms/");
        else
          message.SetStringParam(CMediaSourceSettings::GetInstance().GetDefaultSource(MediaSection::GAMES));
      }

      m_dlgProgress = CServiceBroker::GetGUI()->GetWindowManager().GetWindow<CGUIDialogProgress>(
          WINDOW_DIALOG_PROGRESS);

      break;
    }
    case GUI_MSG_CLICKED:
    {
      if (OnClickMsg(message.GetSenderId(), message.GetParam1()))
        return true;
      break;
    }
    default:
      break;
  }
  return CGUIMediaWindow::OnMessage(message);
}

bool CGUIWindowGames::OnClickMsg(int controlId, int actionId)
{
  if (!m_viewControl.HasControl(controlId)) // list/thumb control
    return false;

  const int iItem = m_viewControl.GetSelectedItem();

  CFileItemPtr pItem = m_vecItems->Get(iItem);
  if (!pItem)
    return false;

  switch (actionId)
  {
    case ACTION_DELETE_ITEM:
    {
      if (pItem->HasProperty("gameid") && !pItem->HasProperty("releaseid"))
      {
        OnRemoveFromLibrary(iItem);
        return true;
      }
      // Is delete allowed?
      if (!pItem->HasProperty("releaseid") &&
          CServiceBroker::GetSettingsComponent()->GetSettings()->GetBool(
              CSettings::SETTING_FILELISTS_ALLOWFILEDELETION))
      {
        OnDeleteItem(iItem);
        return true;
      }
      break;
    }
    case ACTION_PLAYER_PLAY:
    {
      if (CanPlay(*pItem))
      {
        PlayGame(*pItem);
        return true;
      }
      break;
    }
    case ACTION_SHOW_INFO:
    {
      if (!m_vecItems->IsPlugin())
      {
        if (pItem->HasAddonInfo())
        {
          CGUIDialogAddonInfo::ShowForItem(pItem);
          return true;
        }
        if (pItem->HasProperty("gameid"))
        {
          if (CGUIDialogGameInfo::ShowFor(pItem))
            PlayGame(*pItem);
          return true;
        }
      }
      break;
    }
    default:
      break;
  }

  return false;
}

void CGUIWindowGames::SetupShares()
{
  CGUIMediaWindow::SetupShares();

  // Don't convert zip files to directories. Otherwise, the files will be
  // opened and scanned for games with a valid extension. If none are found,
  // the .zip won't be shown.
  //
  // This is a problem for MAME roms, because the files inside the .zip don't
  // have standard extensions.
  //
  m_rootDir.SetFlags(XFILE::DIR_FLAG_NO_FILE_DIRS);
}

bool CGUIWindowGames::OnClick(int iItem, const std::string& player /* = "" */)
{
  CFileItemPtr item = m_vecItems->Get(iItem);
  if (item)
  {
    // A playlist is opened, not played, and a new one is made in the editor
    if (!item->IsFolder() && !PLAYLIST::IsSmartPlayList(*item) && !PLAYLIST::IsPlayList(*item) &&
        !URIUtils::IsProtocol(item->GetPath(), "newsmartplaylist"))
    {
      if (!CGameUtils::OnSelect(item))
        PlayGame(*item);
      return true;
    }
  }

  return CGUIMediaWindow::OnClick(iItem, player);
}

void CGUIWindowGames::GetContextButtons(int itemNumber, CContextButtons& buttons)
{
  CFileItemPtr item = m_vecItems->Get(itemNumber);

  if (item && !item->GetProperty("pluginreplacecontextitems").asBoolean())
  {
    if (m_vecItems->IsVirtualDirectoryRoot() || m_vecItems->IsSourcesPath())
    {
      // Context buttons for a sources path, like "Add Source", "Remove Source", etc.
      CGUIDialogContextMenu::GetContextButtons(MediaSection::GAMES, item, buttons);
    }
    else
    {
      // A library game's Play comes first in the menu, from the context menu manager
      if (CanPlay(*item) && !CONTEXTMENU::CGamePlay().IsVisible(*item))
      {
        buttons.Add(CONTEXT_BUTTON_PLAY_ITEM, 208); // Play
      }

      // A machine in the library is where the emulator and the picture belong;
      // a single game may still override what its machine chose
      if (item->HasProperty("platformid") || (!item->IsFolder() && CanPlay(*item)))
      {
        buttons.Add(CONTEXT_BUTTON_SET_DEFAULT_EMULATOR, 35510); // "Default emulator"
        buttons.Add(CONTEXT_BUTTON_SET_DEFAULT_VIDEO_FILTER, 35726); // "Default video filter"
      }

      // A smart playlist is edited where it is listed, as video and music do
      if (PLAYLIST::IsSmartPlayList(*item) || PLAYLIST::IsSmartPlayList(*m_vecItems))
        buttons.Add(CONTEXT_BUTTON_EDIT_SMART_PLAYLIST, 586); // "Edit smart playlist"

      // A shelf of the library can be described again, which is how games a
      // catalogue did not know when they were scanned are picked up later
      if (item->IsFolder() && URIUtils::IsProtocol(item->GetPath(), "gamedb"))
        buttons.Add(CONTEXT_BUTTON_REFRESH_THUMBS, 184); // "Refresh"

      // A library game has an information dialog and can be described again
      if (item->HasProperty("gameid") && !item->HasProperty("releaseid"))
      {
        buttons.Add(CONTEXT_BUTTON_INFO, 19033); // "Information"
        buttons.Add(CONTEXT_BUTTON_REFRESH_THUMBS, 184); // "Refresh"
        if (item->HasGameInfoTag() && item->GetGameInfoTag()->GetReleaseCount() > 1)
          buttons.Add(CONTEXT_BUTTON_CHOOSE_GAME_VERSION, 35761); // "Choose version"
      }

      // A version of a library game can be made the one that plays
      if (item->HasProperty("releaseid") && !item->GetProperty("isdefaultrelease").asBoolean())
        buttons.Add(CONTEXT_BUTTON_SET_DEFAULT, 35551); // "Set as default version"

      // A folder of games is given its platform, scraper, emulator and filter in one place
      if (item->IsFolder() && !m_vecItems->IsPlugin() && !URIUtils::IsProtocol(item->GetPath(), "gamedb"))
      {
        buttons.Add(CONTEXT_BUTTON_SET_CONTENT, 20333); // "Set content"
        CGameDatabase db;
        if (db.Open() && db.GetPlatformIdForPath(item->GetPath()) > 0)
          buttons.Add(CONTEXT_BUTTON_SCAN, 35540); // "Scan to library"
      }

      // A library game is taken out of the library, as a film is; deleting or
      // renaming its file would leave the library pointing at nothing
      if (item->HasProperty("gameid") && !item->HasProperty("releaseid"))
      {
        buttons.Add(CONTEXT_BUTTON_DELETE, 646); // "Remove from library"
      }
      else if (!item->HasProperty("releaseid") &&
               CServiceBroker::GetSettingsComponent()->GetSettings()->GetBool(
                   CSettings::SETTING_FILELISTS_ALLOWFILEDELETION) &&
               !item->IsReadOnly())
      {
        buttons.Add(CONTEXT_BUTTON_DELETE, 117);
        buttons.Add(CONTEXT_BUTTON_RENAME, 118);
      }
    }
  }

  CGUIMediaWindow::GetContextButtons(itemNumber, buttons);
}

bool CGUIWindowGames::OnContextButton(int itemNumber, CONTEXT_BUTTON button)
{
  CFileItemPtr item = m_vecItems->Get(itemNumber);
  if (item)
  {
    if (m_vecItems->IsVirtualDirectoryRoot() || m_vecItems->IsSourcesPath())
    {
      if (CGUIDialogContextMenu::OnContextButton(MediaSection::GAMES, item, button))
      {
        Update(m_vecItems->GetPath());
        return true;
      }
    }
    switch (button)
    {
      case CONTEXT_BUTTON_PLAY_ITEM:
        PlayGame(*item);
        return true;
      case CONTEXT_BUTTON_SET_DEFAULT_EMULATOR:
        CGameUtils::ChooseAndSetDefaultGameClient(*item);
        return true;
      case CONTEXT_BUTTON_SET_DEFAULT_VIDEO_FILTER:
        CGameUtils::ChooseAndSetDefaultVideoFilter(*item);
        return true;
      case CONTEXT_BUTTON_SET_CONTENT:
      {
        bool scanNow = false;
        if (CGUIDialogGameContentSettings::Show(item->GetPath(), scanNow) && scanNow)
          CGameLibraryQueue::GetInstance().ScanLibrary(item->GetPath());
        return true;
      }
      case CONTEXT_BUTTON_SCAN:
        CGameLibraryQueue::GetInstance().ScanLibrary(item->GetPath());
        return true;
      case CONTEXT_BUTTON_REFRESH_THUMBS:
      {
        if (item->HasProperty("gameid"))
        {
          CGameLibraryQueue::GetInstance().RefreshGame(
              static_cast<int>(item->GetProperty("gameid").asInteger()), true);
          return true;
        }

        // A folder of the library: every game under it, asked about again
        CFileItemList games;
        if (XFILE::CDirectory::GetDirectory(item->GetPath(), games, "", XFILE::DIR_FLAG_DEFAULTS))
        {
          std::vector<int> ids;
          for (const auto& game : games)
          {
            const int idGame = static_cast<int>(game->GetProperty("gameid").asInteger());
            if (idGame > 0)
              ids.emplace_back(idGame);
          }
          if (!ids.empty())
            CGameLibraryQueue::GetInstance().RefreshGames(std::move(ids));
        }
        return true;
      }
      case CONTEXT_BUTTON_CHOOSE_GAME_VERSION:
        ChooseVersionAndPlay(static_cast<int>(item->GetProperty("gameid").asInteger()));
        return true;
      case CONTEXT_BUTTON_SET_DEFAULT:
      {
        CGameDatabase db;
        if (db.Open() &&
            db.SetDefaultRelease(static_cast<int>(item->GetProperty("gameid").asInteger()),
                                 static_cast<int>(item->GetProperty("releaseid").asInteger())))
          Refresh(true);
        return true;
      }
      case CONTEXT_BUTTON_INFO:
        if (item->HasProperty("gameid"))
        {
          if (CGUIDialogGameInfo::ShowFor(item))
            PlayGame(*item);
        }
        else
          CGUIDialogAddonInfo::ShowForItem(item);
        return true;
      case CONTEXT_BUTTON_EDIT_SMART_PLAYLIST:
      {
        // The path is copied because opening the editor destroys our items
        const std::string playlist =
            PLAYLIST::IsSmartPlayList(*item) ? item->GetPath() : m_vecItems->GetPath();
        if (CGUIDialogSmartPlaylistEditor::EditPlaylist(
                playlist, CGUIDialogSmartPlaylistEditor::Mode::GAMES))
          Refresh(true);
        return true;
      }
      case CONTEXT_BUTTON_DELETE:
        if (item->HasProperty("gameid"))
          OnRemoveFromLibrary(itemNumber);
        else
          OnDeleteItem(itemNumber);
        return true;
      case CONTEXT_BUTTON_RENAME:
        OnRenameItem(itemNumber);
        return true;
      default:
        break;
    }
  }
  return CGUIMediaWindow::OnContextButton(itemNumber, button);
}

bool CGUIWindowGames::OnAddMediaSource()
{
  return CGUIDialogMediaSource::ShowAndAddMediaSource(MediaSection::GAMES);
}

bool CGUIWindowGames::Update(const std::string& strDirectory, bool updateFilterPath /* = true */)
{
  if (m_thumbLoader.IsLoading())
    m_thumbLoader.StopThread();

  if (!CGUIMediaWindow::Update(strDirectory, updateFilterPath))
    return false;

  // Games carry no artwork of their own: nothing scrapes them and the add-ons
  // that run them describe the emulator rather than the game. What a collection
  // does have is images sitting beside the files, so a platform folder shows
  // the system it holds and a game shows its own cover.
  m_thumbLoader.Load(*m_vecItems);

  return true;
}

bool CGUIWindowGames::GetDirectory(const std::string& strDirectory, CFileItemList& items)
{
  if (!CGUIMediaWindow::GetDirectory(strDirectory, items))
    return false;

  // Now we must account for file folders not handled by DIR_FLAG_NO_FILE_DIRS
  for (int i = 0; i < items.Size(); ++i)
  {
    CFileItemPtr item = items[i];
    // A game the library knows is one game, whatever it is packed in. Neo Geo
    // and the arcade sets are zips, and turning those into folders means
    // choosing a game lists the ROMs inside it rather than opening the game.
    if (item->HasGameInfoTag() && item->GetGameInfoTag()->GetDatabaseId() > 0)
      continue;
    if (item->IsFolder() || !item->IsFileFolder(FileFolderType::ALWAYS))
      continue;

    auto [pDirectory, fileFolder]{XFILE::CFileDirectoryFactory::Create(item->GetURL(), *item)};
    if (pDirectory && PLAYLIST::IsSmartPlayList(*item))
    {
      // Listing a smart playlist runs its query, so it isn't checked for games
      if (fileFolder)
      {
        fileFolder->SetFolder(true);
        *(items.begin() + i) = std::move(fileFolder);
      }
    }
    else if (pDirectory)
    {
      // Check for empty file folders
      CFileItemList fileFolderItems;
      const CURL fileFolderUrl{fileFolder ? fileFolder->GetURL() : item->GetURL()};
      if (!pDirectory->GetDirectory(fileFolderUrl, fileFolderItems) || fileFolderItems.IsEmpty())
      {
        items.Remove(i);
        --i;
        continue;
      }

      // Show the file folder if it contains games or subfolders, else keep the regular file
      if (fileFolder &&
          std::ranges::any_of(fileFolderItems,
                              [](const CFileItemPtr& fileFolderItem)
                              {
                                return fileFolderItem->IsFolder() ||
                                       CGameUtils::HasGameExtension(fileFolderItem->GetPath());
                              }))
      {
        *(items.begin() + i) = std::move(fileFolder);
      }
    }
    else
    {
      if (fileFolder)
      {
        item = fileFolder;
        *(items.begin() + i) = std::move(fileFolder);
      }

      // File folder contains a single file and was collapsed down. Remove it
      // if not a game.
      if (!CGameUtils::HasGameExtension(item->GetPath()))
      {
        items.Remove(i);
        --i;
      }
    }
  }

  // Set label
  if (URIUtils::PathEquals(items.GetPath(), "special://gameplaylists/", true))
  {
    const auto newPlaylist = std::make_shared<CFileItem>("newsmartplaylist://games", false);
    newPlaylist->SetLabel(
        CServiceBroker::GetResourcesComponent().GetLocalizeStrings().Get(21437));
    newPlaylist->SetArt("icon", "DefaultAddSource.png");
    newPlaylist->SetLabelPreformatted(true);
    items.Add(newPlaylist);
    items.SetLabel(CServiceBroker::GetResourcesComponent().GetLocalizeStrings().Get(136)); // "Playlists"
  }

  std::string label;
  if (items.GetLabel().empty())
  {
    if (URIUtils::IsProtocol(items.GetPath(), "gamedb"))
    {
      label = XFILE::CGameDatabaseDirectory::GetLabel(items.GetPath());
    }
    else
    {
      std::string source;
      if (m_rootDir.IsSource(items.GetPath(),
                             &CMediaSourceSettings::GetInstance().GetSources(MediaSection::GAMES),
                             &source))
        label = std::move(source);
    }
  }

  if (!label.empty())
    items.SetLabel(label);

  // Set content
  std::string content;
  if (items.GetContent().empty())
  {
    if (!items.IsVirtualDirectoryRoot() && // Don't set content for root directory
        !items.IsPlugin()) // Don't set content for plugins
    {
      content = "games";
    }
  }

  if (!content.empty())
    items.SetContent(content);

  // Plugins and add-ons give their own titles
  const bool namedByFile = !items.IsPlugin() && !items.IsAddonsPath();
  const bool replaceLabels =
      namedByFile && CServiceBroker::GetGameServices().GameSettings().ReplaceLabels();

  for (const CFileItemPtr& item : items)
  {
    if (item->IsFolder())
      continue;

    // Ensure a game info tag is created so that files are recognized as games
    CGameInfoTag& tag = *item->GetGameInfoTag();
    if (namedByFile && tag.GetTitle().empty())
    {
      SetInfoFromFileName(tag, item->GetPath());
      if (replaceLabels && !tag.GetTitle().empty())
        item->SetLabel(tag.GetTitle());
    }
  }

  return true;
}

std::string CGUIWindowGames::GetStartFolder(const std::string& dir)
{
  // From CGUIWindowPictures::GetStartFolder()

  if (StringUtils::EqualsNoCase(dir, "plugins") || StringUtils::EqualsNoCase(dir, "addons"))
  {
    return XFILE::CAddonsDirectory::SourcesPathOf(MEDIA::MediaSection::GAMES);
  }

  SetupShares();
  std::vector<CMediaSource> shares;
  m_rootDir.GetSources(shares);
  bool bIsSourceName = false;
  int iIndex = CUtil::GetMatchingSource(dir, shares, bIsSourceName);
  if (iIndex >= 0)
  {
    if (iIndex < static_cast<int>(shares.size()) && shares[iIndex].GetLockInfo().IsLocked())
    {
      CFileItem item(shares[iIndex]);
      if (!g_passwordManager.IsItemUnlocked(&item, MediaSection::GAMES))
        return "";
    }
    if (bIsSourceName)
      return shares[iIndex].strPath;
    return dir;
  }
  return CGUIMediaWindow::GetStartFolder(dir);
}

void CGUIWindowGames::OnItemInfo(int itemNumber)
{
  CFileItemPtr item = m_vecItems->Get(itemNumber);
  if (!item)
    return;

  if (!m_vecItems->IsPlugin())
  {
    if (item->IsPlugin() || item->IsScript())
      CGUIDialogAddonInfo::ShowForItem(item);
  }
}

void CGUIWindowGames::OnRemoveFromLibrary(int itemNumber)
{
  CFileItemPtr item = m_vecItems->Get(itemNumber);
  if (!item)
    return;

  if (CGameLibraryQueue::GetInstance().IsRunning())
  {
    MESSAGING::HELPERS::ShowOKDialogText(CVariant{257}, CVariant{14057});
    return;
  }

  const std::string question = StringUtils::Format(
      CServiceBroker::GetResourcesComponent().GetLocalizeStrings().Get(433), item->GetLabel());
  if (!CGUIDialogYesNo::ShowAndGetInput(CVariant{646}, CVariant{question}))
    return;

  const int idGame = static_cast<int>(item->GetProperty("gameid").asInteger());
  CGameDatabase db;
  if (!db.Open() || !db.DeleteGame(idGame))
    return;

  CServiceBroker::GetAnnouncementManager()->Announce(
      ANNOUNCEMENT::GameLibraryEvent{ANNOUNCEMENT::EVENT::LIBRARY::Remove{
          .type = KODI::MEDIA::TYPE::GAME, .id = idGame}});

  Refresh(true);
}

void CGUIWindowGames::ChooseVersionAndPlay(int idGame)
{
  CFileItemList versions;
  if (!XFILE::CDirectory::GetDirectory("gamedb://titles/" + std::to_string(idGame) + "/", versions,
                                       "", XFILE::DIR_FLAG_DEFAULTS) ||
      versions.IsEmpty())
    return;

  auto* dialog = CServiceBroker::GetGUI()->GetWindowManager().GetWindow<CGUIDialogSelect>(
      WINDOW_DIALOG_SELECT);
  if (dialog == nullptr)
    return;

  dialog->Reset();
  dialog->SetHeading(CVariant{35761}); // "Choose version"
  dialog->SetItems(versions);
  for (int i = 0; i < versions.Size(); ++i)
  {
    if (versions[i]->GetProperty("isdefaultrelease").asBoolean())
      dialog->SetSelected(i);
  }
  dialog->Open();

  if (dialog->IsConfirmed() && dialog->GetSelectedFileItem())
    PlayGame(*dialog->GetSelectedFileItem());
}

bool CGUIWindowGames::PlayGame(const CFileItem& item)
{
  // Dereference file folders. The check here assumes all "is folder" items
  // passed CanPlay(), e.g. are definitely file folders.
  CFileItem itemCopy{item.IsFolder() ? CFileItem{item, item.GetURL().GetHostName()} : item};
  if (itemCopy.IsFolder())
  {
    itemCopy.SetFolder(false);
    itemCopy.GetGameInfoTag();
  }

  PLAYLIST::Id playlistId = PLAYLIST::Id::TYPE_NONE;
  if (PLAYLIST::IsPlayList(item))
    playlistId = PLAYLIST::Id::TYPE_GAME;

  CServiceBroker::GetAppMessenger()->PostMsg(
      TMSG_APPLICATION_PLAY_MEDIA, static_cast<int>(playlistId), -1, new CFileItem(itemCopy), "");
  return true;
}

bool CGUIWindowGames::CanPlay(const CFileItem& item) const
{
  // A platform's folder carries game details too, but only a game is played
  if (item.IsGame() && !item.IsFolder())
    return true;

  if (item.IsFolder())
  {
    // Check for file folders
    CURL url{item.GetPath()};
    if (url.GetFileName().empty() && URIUtils::IsZIP(url.GetHostName()))
      return true;
  }

  return false;
}
