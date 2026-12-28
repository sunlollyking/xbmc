/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "GameClientTable.h"
#include "VideoSettingsTable.h"
#include "dbwrappers/Database.h"
#include "games/library/GameLibraryTypes.h"
#include "games/library/GameScraper.h"
#include "media/MediaType.h"
#include "utils/Artwork.h"

#include <map>
#include <set>
#include <string>
#include <vector>

#include <tinyxml2.h>

class CFileItem;
class CFileItemList;
class CDbUrl;
struct SortDescription;

namespace dbiplus
{
class field_value;
using sql_record = std::vector<field_value>;
} // namespace dbiplus

namespace KODI
{
namespace GAME
{
class CGameInfoTag;
class CGameDbUrl;

/*!
 * \brief Base name of the database file, before the schema version suffix
 *
 * Kodi opens "Games" + the schema version, so this is the name every version
 * of the file shares. Changing it orphans the user's existing database.
 */
constexpr const char* GAME_DATABASE_NAME = "Games";

/*!
 * \ingroup games
 *
 * \brief What the scanner needs to know about a folder it was pointed at
 *
 * Stored on the path table and inherited by every folder below it, so a
 * whole platform is set up once at its root.
 */
struct GamePathContent
{
  std::string path; //!< The folder the platform was set on
  int idPlatform{-1};
  std::string scraper;
  std::string settings;
  bool scanRecursive{true};
  bool useFolderNames{false};
  bool noUpdate{false};
  bool exclude{false};

  bool HasContent() const { return idPlatform > 0; }
};

/*!
 * \ingroup games
 *
 * \brief The database of everything Kodi remembers about games
 *
 * The database owns the file and its schema version. The per-path tables
 * (which emulator, which video filter) each own their schema and queries and
 * are reached through an accessor. The library tables share one schema in
 * CGameLibraryDDL and are queried through the methods below, grouped by what
 * they answer about: paths and files, platforms, games, and art.
 */
class CGameDatabase : public CDatabase
{
public:
  CGameDatabase();
  ~CGameDatabase() override;

  // Implementation of CDatabase
  bool Open() override;
  bool GetFilter(CDbUrl& dbUrl, Filter& filter, SortDescription& sorting) override;

  /*!
   * \brief The table remembering which emulator to open a game with
   */
  CGameClientTable& GameClients() { return m_gameClients; }

  /*!
   * \brief The table remembering how a game should be drawn
   */
  CVideoSettingsTable& VideoSettings() { return m_videoSettings; }

  /*!
   * \name Paths and files
   */
  ///@{
  /*!
   * \brief Remember a folder, returning its ID whether it was new or not
   */
  int AddPath(const std::string& path, const std::string& parentPath = "");
  int GetPathId(const std::string& path);
  bool GetPathHash(const std::string& path, std::string& hash);
  bool SetPathHash(const std::string& path, const std::string& hash);

  /*!
   * \brief Record what a folder holds and how to scan it
   */
  bool SetPathContent(const std::string& path, const GamePathContent& content);

  /*!
   * \brief What applies to a folder: its own content, or the nearest folder
   *        above it that has some
   *
   * \param foundDirectly True when the folder itself carries the content
   *
   * \return False when nothing applies or the folder is excluded
   */
  bool GetPathContent(const std::string& path, GamePathContent& content, bool& foundDirectly);

  /*!
   * \brief Every folder that has been given a platform: the roots a library
   *        update scans
   */
  bool GetContentPaths(std::vector<std::string>& paths);

  /*!
   * \brief Every remembered folder under a root, root included
   */
  bool GetSubPaths(const std::string& basePath, std::vector<std::pair<int, std::string>>& paths);

  /*!
   * \brief Remember a file as part of a release, returning its ID
   *
   * A file already known is updated rather than duplicated.
   */
  int AddFile(const std::string& fileNameAndPath, int idRelease, const GameFile& file);
  int GetFileId(const std::string& fileNameAndPath);

  /*!
   * \brief The emulators that hold the arcade set at a path, best first
   */
  std::vector<EmulatorRomset> GetRomsetsForFile(const std::string& fileNameAndPath);

  /*!
   * \brief A file in the library that holds an arcade set, whatever it is called
   */
  std::string GetFileForRomset(const std::string& romset);
  int GetGameIdByFile(const std::string& fileNameAndPath);
  bool GetFilesForRelease(int idRelease, std::vector<GameFile>& files);

  /*!
   * \brief Count a play of a file, now
   */
  bool MarkPlayed(const std::string& fileNameAndPath);

  /*!
   * \brief Add to the time a game file has been played for
   *
   * \param fileNameAndPath The file that was played
   * \param seconds How long this session lasted
   */
  bool AddPlayTime(const std::string& fileNameAndPath, unsigned int seconds);

  /*!
   * \brief Mark completed the game a file belongs to
   *
   * \param fileNameAndPath A file of the game
   */
  bool SetCompletedForFile(const std::string& fileNameAndPath);

  /*!
   * \brief Mark beaten the game a file belongs to
   *
   * \param fileNameAndPath A file of the game
   */
  bool SetBeatenForFile(const std::string& fileNameAndPath);

  /*!
   * \brief Keep the high scores of the game a file belongs to
   *
   * \param fileNameAndPath A file of the game
   * \param scores The table, as CGameHighScores::Serialize() writes it
   */
  bool SetHighScoresForFile(const std::string& fileNameAndPath, const std::string& scores);
  ///@}

  /*!
   * \name Platforms
   */
  ///@{
  /*!
   * \brief Add a platform, or update the one with the same slug
   *
   * \return The platform's ID, or -1
   */
  int AddPlatform(const PlatformInfo& platform);

  //! \brief Store what a scraper said about a platform
  bool SetPlatformDetails(const PlatformInfo& platform);

  /*!
   * \brief What a platform's games play with unless a game says otherwise
   *
   * A collection is arranged by machine, and the emulator and the picture
   * belong to the machine rather than to the folder a file happens to sit in.
   */
  bool SetPlatformDefaults(int idPlatform,
                           const std::string& gameClient,
                           const std::string& videoFilter);

  /*!
   * \brief How a platform's games are drawn unless a game or its folder says
   * otherwise
   *
   * \param settings The filter, stretch mode, rotation and bezel, each unset
   *        for none
   */
  bool SetPlatformVideoDefaults(int idPlatform, const GameVideoSettings& settings);

  //! \brief When a scraper last described a game, or empty if none has
  std::string GetLastScraped(int idGame);

  //! \brief The platform of the game a file belongs to, or -1
  int GetPlatformIdForGame(const std::string& path);

  /*!
   * \brief Every disc of the game a file belongs to, in order
   *
   * A game of several discs is one game in the library, so the disc manager is
   * handed the whole set rather than the one file that was launched. Empty
   * where the game has a single disc or is not in the library.
   *
   * \sa CGameNameParser::DiscSet()
   */
  std::vector<std::string> GetDiscsForFile(const std::string& path);
  bool GetPlatform(int idPlatform, PlatformInfo& platform);
  bool GetPlatformBySlug(const std::string& slug, PlatformInfo& platform);
  bool GetPlatforms(std::vector<PlatformInfo>& platforms, bool onlyWithGames = false);
  bool GetPlatformsNav(const std::string& baseDir, CFileItemList& items, bool onlyWithGames = true);

  /*!
   * \brief The platform a folder or file belongs to, from the nearest folder
   *        above it that was given one
   */
  int GetPlatformIdForPath(const std::string& path);
  ///@}

  /*!
   * \name Games
   */
  ///@{
  /*!
   * \brief Store a game and everything hanging off it
   *
   * Writes the game, its links, ratings, identifiers, releases and their
   * files, and its art. A game with a database ID is updated in place.
   *
   * \return The game's ID, also written back to the tag, or -1
   */
  int SetDetailsForGame(CGameInfoTag& details, const KODI::ART::Artwork& art);

  /*!
   * \brief Everything about a game
   */
  bool GetGameInfo(int idGame, CGameInfoTag& details);

  /*!
   * \brief The games a gamedb:// URL lists
   */
  bool GetGamesNav(const std::string& baseDir,
                   CFileItemList& items,
                   const SortDescription& sortDescription);
  bool GetGamesByWhere(const std::string& baseDir,
                       const Filter& filter,
                       CFileItemList& items,
                       const SortDescription& sortDescription);

  /*!
   * \brief The values of a facet (genres, years, ...) a gamedb:// URL lists,
   *        each with how many games have it
   */
  bool GetFacetNav(const std::string& baseDir,
                   CFileItemList& items,
                   const Filter& filter = Filter());

  /*!
   * \brief List the platforms that have games a path and a filter let through
   */
  bool GetPlatformsByWhere(const std::string& baseDir, const Filter& filter, CFileItemList& items);

  //! \brief How many games a library path lists, as a listing would show them
  int CountGames(const std::string& baseDir);

  /*!
   * \brief List the series in a path's scope, each pictured by its first game
   */
  bool GetSeriesNav(const std::string& baseDir, CFileItemList& items);

  /*!
   * \brief Fold the games of each series into one entry, as movies fold into
   *        their sets
   *
   * A series with one game in the list is left as the game.
   *
   * \param url The list the games came from, which the entries stay within
   */
  static void FoldSeries(const CGameDbUrl& url, CFileItemList& items);

  /*!
   * \brief The releases of a game, as items that play
   */
  bool GetReleasesNav(const std::string& baseDir, CFileItemList& items);

  bool DeleteGame(int idGame);

  /*!
   * \brief Fold one game into another, keeping its releases
   *
   * A game the file name named one thing and the catalogue later named another
   * can end up being the game a second row already is. The releases move
   * across, anything the survivor lacks is copied over, and the emptied row
   * goes.
   */
  bool MergeGameInto(int idFrom, int idInto);
  /*!
   * \brief Every game of a platform with this id from a provider, oldest first
   */
  std::vector<int> FindGamesByUniqueId(int idPlatform,
                                       const std::string& type,
                                       const std::string& value,
                                       int exceptGame = -1);

  /*!
   * \brief Every game of a platform whose title has this key, oldest first
   */
  std::vector<int> FindGamesByTitleKey(int idPlatform,
                                       const std::string& titleKey,
                                       int exceptGame = -1);
  bool SetDefaultRelease(int idGame, int idRelease);
  bool SetFavourite(int idGame, bool favourite);
  //! Completing a game beats it too
  bool SetCompleted(int idGame, bool completed);
  //! A game that is not beaten is not completed either
  bool SetBeaten(int idGame, bool beaten);

  //! \brief How often a game was played, over every file it has
  bool SetPlayCount(int idGame, int count);

  /*!
   * \brief Record how far the signed-in person has got with each game
   *
   * Keyed by the id the source keeps the count under. A game not named in
   * the answer has not been played, so its count is cleared rather than left
   * to go stale.
   *
   * \return How many games the answer matched
   */
  int SetAchievementProgress(const std::string& source,
                             const std::map<std::string, GameProgress>& progress);

  /*!
   * \brief Write the library out as XML
   *
   * \param path Where to write it
   * \param singleFile One gamedb.xml for the whole library, rather than an
   *                   NFO beside each game
   * \param images Copy the artwork alongside
   * \param overwrite Replace files that are already there
   */
  void ExportToXML(const std::string& path,
                   bool singleFile = true,
                   bool images = false,
                   bool overwrite = false);

  /*!
   * \brief Read back what a person did with their games
   *
   * Matches an exported game to one in the library by the file it came from,
   * then by whichever catalogue named it. Only play count, favourite,
   * completed and the person's own rating are restored: everything a scraper
   * knows, a rescan fetches again and more recently.
   */
  void ImportFromXML(const std::string& path);

  //! \brief The classification boards a person wants to see, in their order
  static std::vector<std::string> PreferredAgeRatingBoards();

  /*!
   * \brief Gives an item the age it is grouped under, for a skin to show
   *
   * Sets "age" (e.g. 16) and, where the preferred board has a classification
   * for it, "ageratingboard" and "agerating" (e.g. "BBFC" and "15"), so a
   * skin can show that board's mark whichever board rated the game.
   *
   * \param age An age from CGameAgeRatings::AGES, or 0 to clear them
   */
  static void SetAgeProperties(CFileItem& item, int age);

  /*!
   * \brief Put how far a game has been played through, and how long it takes,
   *        on its item
   *
   * Sets "beaten" and "completion" ("Beaten" or "Completed") for a game that
   * has been beaten, and "timetobeat" (one line, e.g. "12 h · 100%: 30 h") with
   * "timetobeatmain", "timetobeatextras" and "timetobeatcomplete" where they
   * are known.
   */
  static void SetCompletionProperties(CFileItem& item, const CGameInfoTag& game);

  //! \brief Put a game's series, "series", "seriesid" and "spinoff", on its item
  static void SetSeriesProperties(CFileItem& item, const CGameInfoTag& game);

  /*!
   * \brief Put a game's high scores on its item: "highscore", the best score
   *        and who set it, and "highscores", the table as text
   */
  static void SetHighScoreProperties(CFileItem& item, const CGameInfoTag& game);

  /*!
   * \brief Put how a game is played together on one machine on its item:
   *        "coopdetails", e.g. "2 players · drop-in · split screen"
   */
  static void SetCoopProperties(CFileItem& item, const CGameInfoTag& game);

  /*!
   * \brief Put what a game was age rated for on its item, "ageratingcontent",
   *        e.g. "Violence, Bad Language"
   *
   * The reasons come from the first board, in the person's order, that gives
   * any. A board other than the first rating's is named, as it may rate
   * differently.
   */
  static void SetAgeContentProperties(CFileItem& item, const CGameInfoTag& game);

  /*!
   * \brief Put the languages a game can be played in on its item, "languagesupport",
   *        e.g. "English, Japanese (spoken)"
   */
  static void SetLanguageProperties(CFileItem& item, const CGameInfoTag& game);

  //! \brief Put how a game can be played on its item, "modes"
  static void SetModeProperties(CFileItem& item, const CGameInfoTag& game);

  //! \brief The languages a game can be played in as JSON, for the library to keep
  static std::string SerializeLanguages(const std::vector<GameLanguage>& languages);

  //! \brief Languages kept by SerializeLanguages()
  static std::vector<GameLanguage> DeserializeLanguages(const std::string& json);

  bool SetUserRating(int idGame, int rating);

  /*!
   * \brief Whether any game has been added
   */
  bool HasContent();

  /*!
   * \brief Forget every file that no longer exists, and whatever is left
   *        with no files
   *
   * \param paths Limit the check to these path IDs, or empty for everything
   *
   * \return The number of games removed, or -1 on failure
   */
  int CleanDatabase(const std::set<int>& paths = {});
  ///@}

  /*!
   * \name Art
   */
  ///@{
  using CDatabase::GetArtForItem;
  using CDatabase::RemoveArtForItem;
  using CDatabase::SetArtForItem;
  bool SetArtForItem(int mediaId,
                     KODI::MEDIA::TYPE mediaType,
                     const std::string& artType,
                     const std::string& url);
  bool SetArtForItem(int mediaId, KODI::MEDIA::TYPE mediaType, const KODI::ART::Artwork& art);
  bool GetArtForItem(int mediaId, KODI::MEDIA::TYPE mediaType, KODI::ART::Artwork& art);

  /*!
   * \brief Read the art of many items at once, by id
   *
   * A listing of a full set would otherwise be one query per game. Leaves out
   * what IsListingArt() does.
   */
  bool GetArtForItems(const std::vector<int>& mediaIds,
                      KODI::MEDIA::TYPE mediaType,
                      std::map<int, KODI::ART::Artwork>& art);

  //! \brief Let a skin that asks for a thumb or a poster find the box front
  static void AddDefaultArt(KODI::ART::Artwork& art);

  /*!
   * \brief Whether a listing carries a type of art for its games
   *
   * The library keeps every picture of a game, numbered from the second of a
   * kind on ("boxfront1"). Those are most of its art, and in a listing only a
   * skin cycling fanart asks for one, so the others are left to the information
   * dialog, which reads them itself.
   */
  static bool IsListingArt(const std::string& type);

  //! \brief Ask for a box's spines upright, since some are scanned on their side
  static void StandSpinesUpright(KODI::ART::Artwork& art);
  std::string GetArtForItem(int mediaId, KODI::MEDIA::TYPE mediaType, const std::string& artType);
  bool RemoveArtForItem(int mediaId, KODI::MEDIA::TYPE mediaType, const std::string& artType);
  bool GetArtTypes(KODI::MEDIA::TYPE mediaType, std::vector<std::string>& artTypes);
  ///@}

protected:
  // Implementation of CDatabase
  void CreateTables() override;
  void CreateAnalytics() override;
  void UpdateTables(int version) override;
  int GetSchemaVersion() const override { return 20; }
  const char* GetBaseDBName() const override { return GAME_DATABASE_NAME; }

private:
  //! \brief Bring regions stored by name, "USA", to the codes they're stored by now
  void UpdateRegionCodes();
  std::string GetPlayPathForGame(int idGame);
  void ExportArt(int idGame,
                 const std::string& playPath,
                 const std::string& artDir,
                 bool overwrite);
  int FindGameForImport(const tinyxml2::XMLElement* element, const CGameInfoTag& tag);

  int RunQuery(const std::string& sql);
  std::vector<int> FindGames(const std::string& sql);

  // Lookup tables (genre, tag, company, collection, region)
  int AddLookup(const std::string& table,
                const std::string& idColumn,
                const std::string& name,
                const std::string& nameColumn = "name");
  void SetLinks(const std::string& linkTable,
                const std::string& idColumn,
                const std::string& lookupTable,
                const std::string& lookupIdColumn,
                int idGame,
                const std::vector<std::string>& names);
  std::vector<std::string> GetLinkNames(const std::string& linkTable,
                                        const std::string& idColumn,
                                        const std::string& lookupTable,
                                        const std::string& lookupIdColumn,
                                        int idGame,
                                        const std::string& nameColumn = "name");
  void SetCharacters(int idGame, const std::vector<GameCharacter>& characters);
  std::vector<GameCharacter> GetCharacters(int idGame);

  // Games
  void GetDetailsForGame(const dbiplus::sql_record* record, CGameInfoTag& details);
  void GetReleasesForGame(int idGame, std::vector<GameRelease>& releases);
  int SetReleaseForGame(int idGame, GameRelease& release);
  void SetRatingsForGame(int idGame, CGameInfoTag& details);
  void SetUniqueIdsForGame(int idGame, CGameInfoTag& details);
  void SetAgeRatingsForGame(int idGame, const CGameInfoTag& details);
  void LoadRatings(int idGame, CGameInfoTag& details);
  void LoadUniqueIds(int idGame, CGameInfoTag& details);
  void LoadAgeRatings(int idGame, CGameInfoTag& details);

  /*!
   * \brief SQL for the age a game_view row is grouped under, 0 for none
   *
   * The age of its classification from the board first in
   * PreferredAgeRatingBoards() that has one; see CGameAgeRatings.
   */
  std::string GameAgeSQL();
  bool GetFilter(CGameDbUrl& url, Filter& filter, SortDescription& sorting);

  static std::string ChildPath(const std::string& base, const std::string& child);

  // Platforms
  void GetPlatformFromRecord(PlatformInfo& platform);
  void SetPlatformIds(int idPlatform, const std::map<std::string, std::string>& providerIds);

  // Tables
  CGameClientTable m_gameClients{*this};
  CVideoSettingsTable m_videoSettings{*this};
};
} // namespace GAME
} // namespace KODI
