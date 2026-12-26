/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "GameLibraryQuery.h"

#include "FileItem.h"
#include "FileItemList.h"
#include "games/database/GameDatabase.h"
#include "games/library/GameDbUrl.h"
#include "media/LibraryQueryRule.h"
#include "utils/SortUtils.h"

#include <algorithm>
#include <array>
#include <memory>
#include <utility>

namespace KODI::GAME::LIBRARY_QUERY
{

namespace
{
using MEDIA::LIBRARY_QUERY::BROWSE;
using MEDIA::LIBRARY_QUERY::GROUP;

std::string Column(Field field)
{
  return DatabaseUtils::GetField(field, MEDIA::TYPE::GAME, DatabaseQueryPart::WHERE);
}

struct LinkedField
{
  Field field;
  std::string_view linkTable;
  std::string_view idColumn;
  std::string_view lookupTable;
};

constexpr std::array<LinkedField, 7> LINKED_FIELDS{{
    {Field::GENRE, "genre_link", "idGenre", "genre"},
    {Field::TAG, "tag_link", "idTag", "tag"},
    {Field::SET, "collection_link", "idCollection", "collection"},
    {Field::DEVELOPER, "developer_link", "idCompany", "company"},
    {Field::STUDIO, "publisher_link", "idCompany", "company"},
    {Field::GAME_MODE, "gamemode_link", "idGameMode", "gamemode"},
    {Field::GAME_CHARACTER, "gamecharacter_link", "idCharacter", "gamecharacter"},
}};

constexpr std::array<std::pair<GROUP, std::string_view>, 7> GROUP_LISTINGS{{
    {GROUP::SET, "gamedb://collections/"},
    {GROUP::PLATFORM, "gamedb://platforms/"},
    {GROUP::GENRE, "gamedb://genres/"},
    {GROUP::YEAR, "gamedb://years/"},
    {GROUP::DEVELOPER, "gamedb://developers/"},
    {GROUP::STUDIO, "gamedb://publishers/"},
    {GROUP::TAG, "gamedb://tags/"},
}};

constexpr std::array<std::pair<BROWSE, std::string_view>, 9> BROWSE_LISTINGS{{
    {BROWSE::TITLES, "gamedb://titles/"},
    {BROWSE::PLATFORMS, "gamedb://platforms/"},
    {BROWSE::GENRES, "gamedb://genres/"},
    {BROWSE::YEARS, "gamedb://years/"},
    {BROWSE::DEVELOPERS, "gamedb://developers/"},
    {BROWSE::STUDIOS, "gamedb://publishers/"},
    {BROWSE::SETS, "gamedb://collections/"},
    {BROWSE::TAGS, "gamedb://tags/"},
    {BROWSE::REGIONS, "gamedb://regions/"},
}};
} // namespace

std::string RuleClause(const MEDIA::CLibraryQueryRule& rule,
                       const std::string& negate,
                       const std::string& param,
                       const std::string& parameter)
{
  const Field field{rule.m_field};
  const std::string id{Column(Field::ID)};

  const auto linked = std::ranges::find(LINKED_FIELDS, field, &LinkedField::field);
  if (linked != LINKED_FIELDS.end())
  {
    const std::string link{linked->linkTable};
    const std::string idColumn{linked->idColumn};
    const std::string lookup{linked->lookupTable};
    return negate + " EXISTS (SELECT 1 FROM " + link + " JOIN " + lookup + " ON " + lookup + "." +
           idColumn + " = " + link + "." + idColumn + " WHERE " + link + ".idGame = " + id +
           " AND " + lookup + ".name" + parameter + ")";
  }

  switch (field)
  {
    case Field::REGION:
      return negate +
             " EXISTS (SELECT 1 FROM gamerelease JOIN release_region ON release_region.idRelease "
             "= gamerelease.idRelease JOIN region ON region.idRegion = release_region.idRegion "
             "WHERE gamerelease.idGame = " +
             id + " AND (region.code" + parameter + " OR region.name" + parameter + "))";
    case Field::AGE_CONTENT:
      return negate + " EXISTS (SELECT 1 FROM agerating WHERE agerating.media_id = " + id +
             " AND agerating.media_type = 'game' AND agerating.descriptors" + parameter + ")";
    case Field::LAST_PLAYED:
    case Field::DATE_ADDED:
      return MEDIA::CLibraryQueryRule::FormatNullableDate(Column(field), rule.m_operator,
                                                          parameter);
    case Field::PLAYCOUNT:
    case Field::USER_RATING:
      return MEDIA::CLibraryQueryRule::FormatNullableNumber(Column(field), rule.m_operator, param,
                                                            parameter);
    default:
      return "";
  }
}

std::string BooleanClause(const MEDIA::CLibraryQueryRule& rule, const std::string& negate)
{
  switch (rule.m_field)
  {
    case Field::FAVOURITE:
    case Field::COMPLETED:
    case Field::COOP:
    case Field::BEATEN:
    case Field::DROP_IN:
    case Field::SPLIT_SCREEN:
      return negate + Column(rule.m_field);
    case Field::HAS_ACHIEVEMENTS:
      return negate + " " + Column(rule.m_field) + " > 0";
    default:
      return "";
  }
}

std::optional<std::string_view> ListingPath(GROUP group)
{
  if (group == GROUP::DEFAULT || group == GROUP::NONE)
    return "gamedb://titles/";

  const auto it =
      std::ranges::find(GROUP_LISTINGS, group, &std::pair<GROUP, std::string_view>::first);
  if (it == GROUP_LISTINGS.end())
    return std::nullopt;
  return it->second;
}

bool ListItems(CGameDatabase& db,
               const std::string& path,
               const SortDescription& sorting,
               CFileItemList& items)
{
  CGameDbUrl url;
  if (!url.FromString(path))
    return false;

  switch (url.GetNode())
  {
    case GameDbNode::GAMES:
      return db.GetGamesByWhere(path, CDatabase::Filter(), items, sorting);
    case GameDbNode::PLATFORMS:
      return db.GetPlatformsByWhere(path, CDatabase::Filter(), items);
    default:
      return db.GetFacetNav(path, items);
  }
}

bool BrowseValues(CGameDatabase& db,
                  BROWSE browse,
                  MEDIA::TYPE itemType,
                  const std::string& baseDir,
                  const CDatabase::Filter& filter,
                  bool countOnly,
                  CFileItemList& items)
{
  if (itemType != MEDIA::TYPE::GAME)
    return false;

  const auto it =
      std::ranges::find(BROWSE_LISTINGS, browse, &std::pair<BROWSE, std::string_view>::first);
  if (it == BROWSE_LISTINGS.end())
    return false;

  const std::string path{baseDir.empty() ? std::string{it->second} : baseDir};
  CFileItemList values;
  bool listed{false};
  if (browse == BROWSE::TITLES)
    listed = db.GetGamesByWhere(path, filter, values, SortDescription{});
  else if (browse == BROWSE::PLATFORMS)
    listed = db.GetPlatformsByWhere(path, filter, values);
  else
    listed = db.GetFacetNav(path, values, filter);
  if (!listed)
    return false;

  if (countOnly)
  {
    const auto total{std::make_shared<CFileItem>()};
    total->SetProperty("total", values.Size());
    items.Add(total);
    return true;
  }
  items.Append(values);
  return true;
}

std::optional<MEDIA::LIBRARY_QUERY::RangeColumn> RangeColumnOf(Field field)
{
  using MEDIA::LIBRARY_QUERY::RangeColumn;
  if (field == Field::YEAR)
    return RangeColumn{"game_view", Column(field), Column(field) + " > 0"};
  if (field == Field::PLAYCOUNT || field == Field::TIME || field == Field::PLAYERS)
    return RangeColumn{"game_view", Column(field), ""};
  return std::nullopt;
}

} // namespace KODI::GAME::LIBRARY_QUERY
