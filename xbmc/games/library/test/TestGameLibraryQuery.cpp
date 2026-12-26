/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "FileItem.h"
#include "FileItemList.h"
#include "dbwrappers/test/DatabaseTestUtils.h"
#include "games/database/GameDatabase.h"
#include "games/library/GameDbUrl.h"
#include "games/library/GameLibraryQuery.h"
#include "games/tags/GameInfoTag.h"
#include "media/LibraryQueryType.h"
#include "utils/Artwork.h"
#include "utils/SortUtils.h"

#include <algorithm>
#include <string>
#include <vector>

#include <gtest/gtest.h>

using namespace KODI;
using namespace GAME;
using KODI::MEDIA::LIBRARY_QUERY::BROWSE;
using KODI::MEDIA::LIBRARY_QUERY::GROUP;

namespace
{
class TestGameLibraryQuery : public testing::Test
{
protected:
  void SetUp() override
  {
    AddGame("Puzzler", "nes", {"Puzzle"}, "Alpha", 1990, false);
    AddGame("Racer", "snes", {"Racing"}, "Beta", 1995, true);
    AddGame("Mixer", "snes", {"Puzzle", "Racing"}, "Alpha", 1995, false);
  }

  CGameDatabase& Db() { return m_db.Get(); }

  int AddGame(const std::string& title,
              const std::string& platform,
              const std::vector<std::string>& genres,
              const std::string& developer,
              unsigned int year,
              bool coop)
  {
    PlatformInfo info;
    info.slug = platform;
    info.name = platform;
    CGameInfoTag tag;
    tag.SetTitle(title);
    tag.SetPlatformId(Db().AddPlatform(info));
    tag.SetPlatformSlug(platform);
    tag.SetPlatform(platform);
    tag.SetGenres(genres);
    tag.SetDevelopers({developer});
    tag.SetYear(year);
    tag.SetCoop(coop);
    const int id{Db().SetDetailsForGame(tag, ART::Artwork{})};
    EXPECT_GT(id, 0) << title;
    return id;
  }

  static std::string Query(const std::string& rules, const std::string& rest = "")
  {
    return R"({"rules":{"and":[)" + rules + R"(]},"type":"games")" + rest + "}";
  }

  static std::string Rule(const std::string& field,
                          const std::string& oper,
                          const std::string& value)
  {
    return R"({"field":")" + field + R"(","operator":")" + oper + R"(","value":[")" + value +
           R"("]})";
  }

  std::vector<std::string> List(GROUP group, const std::string& query)
  {
    CGameDbUrl url;
    EXPECT_TRUE(url.FromString(std::string{*LIBRARY_QUERY::ListingPath(group)}));
    url.AddOption("xsp", query);
    CFileItemList items;
    EXPECT_TRUE(LIBRARY_QUERY::ListItems(Db(), url.ToString(), SortDescription{}, items));
    return Labels(items);
  }

  static std::vector<std::string> Labels(const CFileItemList& items)
  {
    std::vector<std::string> labels;
    for (const auto& item : items)
      labels.push_back(item->GetLabel());
    std::ranges::sort(labels);
    return labels;
  }

  using Names = std::vector<std::string>;
  CConnectedTestDatabase<CGameDatabase> m_db{"TestGameLibraryQuery"};
};
} // namespace

TEST_F(TestGameLibraryQuery, RulesPickTheGames)
{
  EXPECT_EQ((Names{"Mixer", "Puzzler"}),
            List(GROUP::DEFAULT, Query(Rule("genre", "is", "Puzzle"))));
  EXPECT_EQ((Names{"Racer"}), List(GROUP::DEFAULT, Query(Rule("genre", "isnot", "Puzzle"))));
  EXPECT_EQ((Names{"Mixer", "Racer"}), List(GROUP::DEFAULT, Query(Rule("platform", "is", "snes"))));
  EXPECT_EQ((Names{"Mixer", "Puzzler"}),
            List(GROUP::DEFAULT, Query(Rule("developer", "is", "Alpha"))));
  EXPECT_EQ((Names{"Racer"}), List(GROUP::DEFAULT, Query(Rule("coop", "true", ""))));
  EXPECT_EQ((Names{"Mixer", "Puzzler", "Racer"}),
            List(GROUP::DEFAULT, Query(Rule("playcount", "is", "0"))));
  EXPECT_EQ((Names{"Mixer"}), List(GROUP::DEFAULT, Query(Rule("year", "is", "1995") + "," +
                                                         Rule("genre", "is", "Puzzle"))));
}

TEST_F(TestGameLibraryQuery, RulesPickByHowAGameIsPlayedAndWhatIsInIt)
{
  PlatformInfo info;
  info.slug = "arcade";
  info.name = "Arcade";
  CGameInfoTag tag;
  tag.SetTitle("Fighter");
  tag.SetPlatformId(Db().AddPlatform(info));
  tag.SetPlatformSlug("arcade");
  tag.SetDropIn(true);
  tag.SetSplitScreen(true);
  tag.SetModes({"Co-operative"});
  tag.SetCharacters({{.name = "Hero", .thumb = ""}});
  tag.SetAgeRatings({{.board = "ESRB", .value = "T", .descriptors = "Fantasy Violence"}});
  const int id{Db().SetDetailsForGame(tag, ART::Artwork{})};
  ASSERT_GT(id, 0);
  Db().SetBeaten(id, true);
  Db().ExecuteQuery("INSERT INTO gamerelease (idRelease, idGame) VALUES (900, " +
                    std::to_string(id) + ")");
  Db().ExecuteQuery("INSERT INTO region (idRegion, code, name) VALUES (900, 'xx', 'Somewhere')");
  Db().ExecuteQuery("INSERT INTO release_region (idRegion, idRelease) VALUES (900, 900)");

  const Names fighter{"Fighter"};
  EXPECT_EQ(fighter, List(GROUP::DEFAULT, Query(Rule("beaten", "true", ""))));
  EXPECT_EQ(fighter, List(GROUP::DEFAULT, Query(Rule("dropin", "true", ""))));
  EXPECT_EQ(fighter, List(GROUP::DEFAULT, Query(Rule("splitscreen", "true", ""))));
  EXPECT_EQ(fighter, List(GROUP::DEFAULT, Query(Rule("agecontent", "contains", "violence"))));
  EXPECT_EQ(fighter, List(GROUP::DEFAULT, Query(Rule("mode", "is", "Co-operative"))));
  EXPECT_EQ(fighter, List(GROUP::DEFAULT, Query(Rule("character", "is", "Hero"))));
  EXPECT_EQ(fighter, List(GROUP::DEFAULT, Query(Rule("region", "is", "xx"))));
  EXPECT_EQ(fighter, List(GROUP::DEFAULT, Query(Rule("region", "is", "Somewhere"))));
  EXPECT_EQ((Names{"Mixer", "Puzzler", "Racer"}),
            List(GROUP::DEFAULT, Query(Rule("beaten", "false", ""))));
}

TEST_F(TestGameLibraryQuery, AGroupHoldsOnlyWhatTheRulesPick)
{
  const std::string alpha{Query(Rule("developer", "is", "Alpha"))};
  EXPECT_EQ((Names{"nes", "snes"}), List(GROUP::PLATFORM, alpha));
  EXPECT_EQ((Names{"snes"}), List(GROUP::PLATFORM, Query(Rule("coop", "true", ""))));
  EXPECT_EQ((Names{"1990", "1995"}), List(GROUP::YEAR, alpha));
  EXPECT_EQ((Names{"Alpha"}), List(GROUP::DEVELOPER, alpha));
}

TEST_F(TestGameLibraryQuery, AFieldsValuesCanBeBrowsed)
{
  const auto values = [this](BROWSE browse)
  {
    CFileItemList items;
    LIBRARY_QUERY::BrowseValues(Db(), browse, MEDIA::TYPE::GAME, "", CDatabase::Filter{}, false,
                                items);
    return Labels(items);
  };
  EXPECT_EQ((Names{"nes", "snes"}), values(BROWSE::PLATFORMS));
  EXPECT_EQ((Names{"Alpha", "Beta"}), values(BROWSE::DEVELOPERS));
  EXPECT_EQ((Names{"Puzzle", "Racing"}), values(BROWSE::GENRES));
  EXPECT_TRUE(values(BROWSE::ACTORS).empty());
}
