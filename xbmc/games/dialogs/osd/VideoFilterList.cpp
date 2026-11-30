/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "VideoFilterList.h"

#include "URL.h"
#include "Util.h"
#include "filesystem/Directory.h"
#include "filesystem/File.h"
#include "filesystem/SpecialProtocol.h"
#include "utils/StringUtils.h"
#include "utils/URIUtils.h"
#include "utils/XBMCTinyXML2.h"
#include "utils/log.h"

#include <memory>
#include <string_view>
#include <utility>

using namespace KODI;
using namespace GAME;

namespace
{
constexpr const char* PRESETS_ADDON_NAME = "game.shader.presets";
constexpr const char* PRESETS_ADDON_DATA = "special://profile/addon_data/game.shader.presets";
constexpr const char* PRESETS_FOLDER = "filters";

//! @todo Have the add-on give us the xml as a string (or parse it)
#if defined(HAS_GLES)
constexpr const char* LIST_FILENAME = "ShaderPresetsGLSLP_GLES.xml";
#elif defined(HAS_GL)
constexpr const char* LIST_FILENAME = "ShaderPresetsGLSLP.xml";
#else
constexpr const char* LIST_FILENAME = "ShaderPresetsHLSLP.xml";
#endif

// RetroArch's line for the preset another one builds on
constexpr std::string_view REFERENCE_DIRECTIVE = "#reference";

std::string GetUserListPath()
{
  return URIUtils::AddFileToFolder(PRESETS_ADDON_DATA, LIST_FILENAME);
}

std::string GetSavedPresetsFolder()
{
  return URIUtils::AddFileToFolder(PRESETS_ADDON_DATA, PRESETS_FOLDER) + "/";
}

std::string GetChildText(const tinyxml2::XMLElement& element, const char* name)
{
  const tinyxml2::XMLElement* child = element.FirstChildElement(name);
  if (child == nullptr || child->GetText() == nullptr)
    return {};

  return child->GetText();
}

void AddChild(CXBMCTinyXML2& xml,
              tinyxml2::XMLElement& parent,
              const char* name,
              const std::string& text)
{
  if (text.empty())
    return;

  tinyxml2::XMLElement* child = xml.NewElement(name);
  child->SetText(text.c_str());
  parent.InsertEndChild(child);
}
} // namespace

bool CVideoFilterList::Load()
{
  m_entries.clear();
  m_presetsFolder.clear();

  std::string listPath;
  std::unique_ptr<CXBMCTinyXML2> xml;

  const std::string homeAddonPath = CSpecialProtocol::TranslatePath(
      URIUtils::AddFileToFolder("special://home", "addons", PRESETS_ADDON_NAME));
  const std::string systemAddonPath = CSpecialProtocol::TranslatePath(
      URIUtils::AddFileToFolder("special://xbmc", "addons", PRESETS_ADDON_NAME));
  const std::string binAddonPath = CSpecialProtocol::TranslatePath(
      URIUtils::AddFileToFolder("special://xbmcbinaddons", PRESETS_ADDON_NAME));

  for (const auto& basePath : {homeAddonPath, systemAddonPath, binAddonPath})
  {
    listPath = URIUtils::AddFileToFolder(basePath, "resources", LIST_FILENAME);

    CLog::LogF(LOGDEBUG, "Looking for shader preset XML at {}", CURL::GetRedacted(listPath));

    if (XFILE::CFile::Exists(listPath))
    {
      xml = std::make_unique<CXBMCTinyXML2>();
      if (xml->LoadFile(listPath) && xml->RootElement() != nullptr)
        break;

      CLog::LogF(LOGERROR, "Couldn't load shader presets from XML, {}",
                 CURL::GetRedacted(listPath));
      xml.reset();
    }
  }

  if (!xml)
    return false;

  // The player's copy replaces the add-on's list, but its relative paths still start from the
  // add-on's presets
  m_presetsFolder = URIUtils::GetBasePath(listPath);
  const std::string userListPath = CSpecialProtocol::TranslatePath(GetUserListPath());
  if (XFILE::CFile::Exists(userListPath))
  {
    auto userXml = std::make_unique<CXBMCTinyXML2>();
    if (userXml->LoadFile(userListPath) && userXml->RootElement() != nullptr)
    {
      xml = std::move(userXml);
      listPath = userListPath;
    }
    else
      CLog::LogF(LOGERROR, "Couldn't load shader presets from XML, {}",
                 CURL::GetRedacted(userListPath));
  }

  for (const tinyxml2::XMLElement* child = xml->RootElement()->FirstChildElement();
       child != nullptr; child = child->NextSiblingElement())
  {
    VideoFilterEntry entry{GetChildText(*child, "path"), GetChildText(*child, "name"),
                           GetChildText(*child, "category")};

    // Presets named their category "folder" before
    if (entry.category.empty())
      entry.category = GetChildText(*child, "folder");

    if (!entry.path.empty())
      m_entries.emplace_back(std::move(entry));
  }

  CLog::Log(LOGDEBUG, "Loaded {} shader presets from XML, {}", m_entries.size(),
            CURL::GetRedacted(listPath));

  return true;
}

bool CVideoFilterList::Save() const
{
  CXBMCTinyXML2 xml;
  xml.InsertEndChild(xml.NewDeclaration());
  tinyxml2::XMLElement* root = xml.NewElement("presets");
  xml.InsertEndChild(root);

  // In the add-on's own format
  for (const VideoFilterEntry& entry : m_entries)
  {
    tinyxml2::XMLElement* preset = xml.NewElement("preset");
    AddChild(xml, *preset, "path", entry.path);
    AddChild(xml, *preset, "folder", entry.category);
    AddChild(xml, *preset, "name", entry.name);
    root->InsertEndChild(preset);
  }

  if (!XFILE::CDirectory::Exists(PRESETS_ADDON_DATA) &&
      !XFILE::CDirectory::Create(PRESETS_ADDON_DATA))
    return false;

  const std::string listPath = GetUserListPath();
  if (!xml.SaveFile(listPath))
  {
    CLog::LogF(LOGERROR, "Couldn't write the video filter list {}", CURL::GetRedacted(listPath));
    return false;
  }

  return true;
}

std::string CVideoFilterList::GetPresetPath(const VideoFilterEntry& entry) const
{
  return ResolvePath(entry.path, m_presetsFolder);
}

std::string CVideoFilterList::GetListPath(const std::string& presetPath) const
{
  return MakeListPath(presetPath, m_presetsFolder);
}

bool CVideoFilterList::IsSavedPreset(const std::string& presetPath)
{
  return URIUtils::PathHasParent(presetPath, GetSavedPresetsFolder(), true);
}

bool CVideoFilterList::WritePreset(const std::string& presetPath,
                                   const std::string& basePresetPath,
                                   const SHADER::ShaderParameterMap& values)
{
  // Read before the preset is written, as it can be the one written
  const std::string basePreset = CSpecialProtocol::TranslatePath(GetBasePreset(basePresetPath));

  std::string preset = StringUtils::Format("{} \"{}\"\n", REFERENCE_DIRECTIVE, basePreset);
  for (const auto& [paramName, paramValue] : values)
    preset += StringUtils::Format("{} = \"{:f}\"\n", paramName, paramValue);

  const std::string folder = GetSavedPresetsFolder();
  if (!XFILE::CDirectory::Exists(folder) && !XFILE::CDirectory::Create(folder))
    return false;

  XFILE::CFile file;
  if (!file.OpenForWrite(presetPath, true) ||
      file.Write(preset.data(), preset.size()) != static_cast<ssize_t>(preset.size()))
  {
    CLog::LogF(LOGERROR, "Couldn't write the video filter {}", CURL::GetRedacted(presetPath));
    return false;
  }

  return true;
}

bool CVideoFilterList::CopyPreset(const std::string& presetPath,
                                  const std::string& sourcePresetPath)
{
  if (IsSavedPreset(sourcePresetPath))
    return XFILE::CFile::Copy(sourcePresetPath, presetPath);

  return WritePreset(presetPath, sourcePresetPath, {});
}

std::string CVideoFilterList::MakePresetPath(const std::string& name,
                                             const std::string& basePresetPath)
{
  const std::string folder = GetSavedPresetsFolder();
  const std::string filename = CUtil::MakeLegalFileName(name);
  const std::string extension = URIUtils::GetExtension(basePresetPath);

  std::string presetPath = URIUtils::AddFileToFolder(folder, filename + extension);
  for (unsigned int i = 2; XFILE::CFile::Exists(presetPath); ++i)
    presetPath =
        URIUtils::AddFileToFolder(folder, StringUtils::Format("{} {}{}", filename, i, extension));

  return presetPath;
}

std::string CVideoFilterList::ResolvePath(const std::string& listPath,
                                          const std::string& presetsFolder)
{
  if (URIUtils::IsURL(listPath) || URIUtils::IsAbsolutePOSIXPath(listPath) ||
      URIUtils::IsDOSPath(listPath))
    return listPath;

  return URIUtils::AddFileToFolder(presetsFolder, listPath);
}

std::string CVideoFilterList::MakeListPath(const std::string& presetPath,
                                           const std::string& presetsFolder)
{
  if (!URIUtils::PathHasParent(presetPath, presetsFolder, true))
    return presetPath;

  std::string folder = CSpecialProtocol::TranslatePath(presetsFolder);
  URIUtils::AddSlashAtEnd(folder);

  std::string listPath = CSpecialProtocol::TranslatePath(presetPath).substr(folder.size());
  StringUtils::Replace(listPath, '\\', '/');
  return listPath;
}

std::string CVideoFilterList::GetBasePreset(const std::string& presetPath)
{
  if (!IsSavedPreset(presetPath))
    return presetPath;

  std::vector<uint8_t> buffer;
  if (XFILE::CFile().LoadFile(presetPath, buffer) <= 0)
    return presetPath;

  for (std::string_view line : StringUtils::Split(std::string(buffer.begin(), buffer.end()), "\n"))
  {
    if (!line.starts_with(REFERENCE_DIRECTIVE))
      continue;

    std::string reference{line.substr(REFERENCE_DIRECTIVE.size())};
    StringUtils::Trim(reference);
    StringUtils::Trim(reference, "\"");
    if (reference.empty())
      break;

    if (!URIUtils::IsAbsolutePOSIXPath(reference) && !URIUtils::IsDOSPath(reference))
      reference = URIUtils::AddFileToFolder(
          URIUtils::GetDirectory(CSpecialProtocol::TranslatePath(presetPath)), reference);

    return reference;
  }

  return presetPath;
}
