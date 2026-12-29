/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "dbwrappers/Database.h"
#include "media/LibraryQueryDatabase.h"
#include "media/LibraryQueryType.h"
#include "media/MediaType.h"
#include "utils/DatabaseUtils.h"

#include <optional>
#include <string>
#include <string_view>

class CFileItemList;
struct SortDescription;

namespace KODI::MEDIA
{
class CLibraryQueryRule;
}

namespace KODI::GAME
{
class CGameDatabase;
}

//! \brief The games database's side of a library query: the SQL its rules take against the game
//! view, and its listings and values.
namespace KODI::GAME::LIBRARY_QUERY
{

/*!
 * \brief The clause of a rule the game view has a form of its own for.
 * \param param one of the rule's values
 * \param parameter the value as the comparison the rule's operator makes of it
 * \return the clause, or nothing where comparing the field's column is all the rule needs
 */
std::string RuleClause(const MEDIA::CLibraryQueryRule& rule,
                       const std::string& negate,
                       const std::string& param,
                       const std::string& parameter);

//! \return the clause of a rule that is true or false, or nothing if the field is not one
std::string BooleanClause(const MEDIA::CLibraryQueryRule& rule, const std::string& negate);

/*!
 * \brief The path that lists the games, or the groups of the games a query matches.
 * \param group DEFAULT or NONE for the games themselves
 * \return nullopt if the library has no such listing
 */
std::optional<std::string_view> ListingPath(MEDIA::LIBRARY_QUERY::GROUP group);

//! \brief Lists a path of the games library: games, platforms or the values of a facet.
bool ListItems(CGameDatabase& db,
               const std::string& path,
               const SortDescription& sorting,
               CFileItemList& items);

/*!
 * \brief Lists the values there are of a kind in the games library, for a field to be given one.
 * \param baseDir the listing whose values are wanted; empty for those of the whole library
 * \param filter narrows the listing
 * \param countOnly asks for one item that carries the number of values as its "total" property
 * \return false if the library has no values of that kind or could not list them
 */
bool BrowseValues(CGameDatabase& db,
                  MEDIA::LIBRARY_QUERY::BROWSE browse,
                  MEDIA::TYPE itemType,
                  const std::string& baseDir,
                  const CDatabase::Filter& filter,
                  bool countOnly,
                  CFileItemList& items);

//! \brief The column a field's range is read from. Nullopt if it has none.
std::optional<MEDIA::LIBRARY_QUERY::RangeColumn> RangeColumnOf(Field field);

} // namespace KODI::GAME::LIBRARY_QUERY
