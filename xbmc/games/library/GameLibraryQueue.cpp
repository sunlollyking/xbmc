/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "GameLibraryQueue.h"

#include "GameInfoScanner.h"
#include "GUIUserMessages.h"
#include "jobs/Job.h"
#include "ServiceBroker.h"
#include "dialogs/GUIDialogProgress.h"
#include "games/database/GameDatabase.h"
#include "guilib/GUIComponent.h"
#include "guilib/GUIMessage.h"
#include "guilib/GUIWindowManager.h"
#include "guilib/WindowIDs.h"
#include "interfaces/AnnouncementEvents.h"
#include "interfaces/AnnouncementManager.h"
#include "messaging/helpers/DialogHelper.h"
#include "resources/LocalizeStrings.h"
#include "resources/ResourcesComponent.h"
#include "threads/SingleLock.h"
#include "utils/Variant.h"
#include "dialogs/GUIDialogExtendedProgressBar.h"
#include "utils/log.h"

#include <mutex>

using namespace KODI;
using namespace GAME;

namespace
{
class CGameLibraryScanningJob : public CJob
{
public:
  CGameLibraryScanningJob(std::string directory, bool showProgress, CGameInfoScanner*& slot)
    : m_directory(std::move(directory)), m_showProgress(showProgress), m_slot(slot)
  {
  }

  const char* GetType() const override { return "GameLibraryScanningJob"; }
  bool CanBeCancelled() const { return true; }

  bool DoWork() override
  {
    m_scanner.ShowDialog(m_showProgress);
    m_slot = &m_scanner;
    m_scanner.Start(m_directory);
    m_slot = nullptr;
    return true;
  }

  bool Equals(const CJob* job) const override
  {
    const auto* other = dynamic_cast<const CGameLibraryScanningJob*>(job);
    return other != nullptr && other->m_directory == m_directory;
  }

private:
  CGameInfoScanner m_scanner;
  std::string m_directory;
  bool m_showProgress;
  CGameInfoScanner*& m_slot;
};

class CGameLibraryRefreshJob : public CJob
{
public:
  CGameLibraryRefreshJob(int idGame, bool interactive)
    : m_idGame(idGame), m_interactive(interactive)
  {
  }

  const char* GetType() const override { return "GameLibraryRefreshJob"; }

  bool DoWork() override
  {
    CGameInfoScanner scanner;
    scanner.SetInteractive(m_interactive);
    return scanner.RefreshGame(m_idGame);
  }

  bool Equals(const CJob* job) const override
  {
    const auto* other = dynamic_cast<const CGameLibraryRefreshJob*>(job);
    return other != nullptr && other->m_idGame == m_idGame;
  }

private:
  int m_idGame;
  bool m_interactive;
};

/*!
 * \brief Describe a list of games again, one after another
 *
 * What a catalogue does not know today it may know next month, so a person can
 * point at a shelf of games nothing described and ask again. The work shows a
 * progress dialog because it is a scan in all but name.
 */
class CGameLibraryRefreshManyJob : public CJob
{
public:
  explicit CGameLibraryRefreshManyJob(std::vector<int> games) : m_games(std::move(games)) {}

  const char* GetType() const override { return "GameLibraryRefreshManyJob"; }

  bool DoWork() override
  {
    CGUIDialogExtendedProgressBar* dialog =
        CServiceBroker::GetGUI()->GetWindowManager().GetWindow<CGUIDialogExtendedProgressBar>(
            WINDOW_DIALOG_EXT_PROGRESS);
    CGUIDialogProgressBarHandle* handle =
        dialog != nullptr ? dialog->GetHandle(CServiceBroker::GetResourcesComponent().GetLocalizeStrings().Get(35540)) : nullptr;

    CGameInfoScanner scanner;
    int done = 0;
    for (const int idGame : m_games)
    {
      if (handle != nullptr)
        handle->SetProgress(done, static_cast<int>(m_games.size()));
      scanner.RefreshGame(idGame);
      ++done;
    }

    if (handle != nullptr)
      handle->MarkFinished();
    CLog::Log(LOGINFO, "GAME: Asked again about {} games", done);
    return true;
  }

private:
  std::vector<int> m_games;
};

class CGameAchievementProgressJob : public CJob
{
public:
  const char* GetType() const override { return "GameAchievementProgressJob"; }

  bool DoWork() override
  {
    std::unique_ptr<CGameScraper> scraper = CGameScraper::CreateDefault();
    if (!scraper)
      return false;

    std::map<std::string, GameProgress> progress;
    if (!scraper->GetProgress(progress) || progress.empty())
      return false;

    CGameDatabase db;
    if (!db.Open())
      return false;

    const int matched = db.SetAchievementProgress("retroachievements", progress);
    CLog::Log(LOGINFO, "GAME: {} of {} games with achievement progress are in the library", matched,
              progress.size());

    CGUIMessage msg(GUI_MSG_NOTIFY_ALL, 0, 0, GUI_MSG_UPDATE);
    CServiceBroker::GetGUI()->GetWindowManager().SendThreadMessage(msg);
    return true;
  }

  bool Equals(const CJob* job) const override
  {
    return dynamic_cast<const CGameAchievementProgressJob*>(job) != nullptr;
  }
};

class CGameLibraryCleaningJob : public CJob
{
public:
  explicit CGameLibraryCleaningJob(std::set<int> paths) : m_paths(std::move(paths)) {}

  const char* GetType() const override { return "GameLibraryCleaningJob"; }

  bool DoWork() override
  {
    CGameDatabase db;
    if (!db.Open())
      return false;

    auto& announcer = *CServiceBroker::GetAnnouncementManager();
    announcer.Announce(ANNOUNCEMENT::GameLibraryEvent{ANNOUNCEMENT::EVENT::LIBRARY::CleanStarted{}});
    const int removed = db.CleanDatabase(m_paths);
    announcer.Announce(ANNOUNCEMENT::GameLibraryEvent{ANNOUNCEMENT::EVENT::LIBRARY::CleanFinished{}});

    CGUIMessage msg(GUI_MSG_NOTIFY_ALL, 0, 0, GUI_MSG_UPDATE);
    CServiceBroker::GetGUI()->GetWindowManager().SendThreadMessage(msg);
    return removed >= 0;
  }

  bool Equals(const CJob* job) const override
  {
    return dynamic_cast<const CGameLibraryCleaningJob*>(job) != nullptr;
  }

private:
  std::set<int> m_paths;
};
} // namespace

CGameLibraryQueue::CGameLibraryQueue() : CJobQueue(false, 1, CJob::PRIORITY_LOW)
{
}

CGameLibraryQueue::~CGameLibraryQueue()
{
  CancelJobs();
}

CGameLibraryQueue& CGameLibraryQueue::GetInstance()
{
  static CGameLibraryQueue instance;
  return instance;
}

void CGameLibraryQueue::ScanLibrary(const std::string& directory, bool showProgress)
{
  std::unique_lock lock(m_critical);
  if (m_scanning)
    return;
  m_scanning = true;
  AddJob(new CGameLibraryScanningJob(directory, showProgress, m_scanner));
}

void CGameLibraryQueue::RefreshGame(int idGame, bool interactive)
{
  if (idGame <= 0)
    return;
  std::unique_lock lock(m_critical);
  AddJob(new CGameLibraryRefreshJob(idGame, interactive));
}

void CGameLibraryQueue::RefreshGames(std::vector<int> games)
{
  if (games.empty())
    return;
  std::unique_lock lock(m_critical);
  AddJob(new CGameLibraryRefreshManyJob(std::move(games)));
}

void CGameLibraryQueue::StopLibraryScanning()
{
  std::unique_lock lock(m_critical);
  if (m_scanner != nullptr)
    m_scanner->Stop();
}

void CGameLibraryQueue::RefreshAchievementProgress()
{
  AddJob(new CGameAchievementProgressJob());
}

bool CGameLibraryQueue::CleanLibrary(const std::set<int>& paths, bool modal)
{
  if (m_scanning)
  {
    CLog::Log(LOGWARNING, "GAME: Cannot clean the library while it is being scanned");
    return false;
  }

  if (!modal)
  {
    std::unique_lock lock(m_critical);
    m_cleaning = true;
    AddJob(new CGameLibraryCleaningJob(paths));
    return true;
  }

  auto* dialog = CServiceBroker::GetGUI()->GetWindowManager().GetWindow<CGUIDialogProgress>(
      WINDOW_DIALOG_PROGRESS);
  if (dialog != nullptr)
  {
    dialog->SetHeading(CVariant{35547});
    dialog->SetLine(0, CVariant{""});
    dialog->SetLine(1, CVariant{""});
    dialog->SetLine(2, CVariant{""});
    dialog->ShowProgressBar(false);
    dialog->Open();
  }

  m_cleaning = true;
  CGameLibraryCleaningJob job(paths);
  const bool ok = job.DoWork();
  m_cleaning = false;

  if (dialog != nullptr)
    dialog->Close();
  return ok;
}

bool CGameLibraryQueue::IsRunning() const
{
  return m_scanning || m_cleaning;
}

void CGameLibraryQueue::OnJobComplete(unsigned int jobID, bool success, CJob* job)
{
  {
    std::unique_lock lock(m_critical);
    if (dynamic_cast<CGameLibraryScanningJob*>(job) != nullptr)
    {
      m_scanning = false;
      m_scanner = nullptr;
    }
    else if (dynamic_cast<CGameLibraryCleaningJob*>(job) != nullptr)
    {
      m_cleaning = false;
    }
  }
  CJobQueue::OnJobComplete(jobID, success, job);
}
