/*
 *  Copyright (C) 2017-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "GameServices.h"

#include "ServiceBroker.h"
#include "controllers/Controller.h"
#include "controllers/ControllerManager.h"
#include "cores/RetroPlayer/shaders/ShaderPresetFactory.h"
#include "games/AchievementRuntime.h"
#include "games/GameSettings.h"
#include "games/GameUtils.h"
#include "games/agents/input/AgentInput.h"
#include "games/database/GameDatabase.h"
#include "games/library/GameHighScores.h"
#include "profiles/ProfileManager.h"
#include "utils/FileExtensionProvider.h"

using namespace KODI;
using namespace GAME;

CGameServices::CGameServices(CControllerManager& controllerManager,
                             RETRO::CGUIGameRenderManager& renderManager,
                             PERIPHERALS::CPeripherals& peripheralManager,
                             CInputManager& inputManager,
                             ADDON::CAddonMgr& addons,
                             CFileExtensionProvider& fileExtensionProvider)
  : m_controllerManager(controllerManager),
    m_gameRenderManager(renderManager),
    m_fileExtensionProvider(fileExtensionProvider),
    m_achievementRuntime(std::make_unique<CAchievementRuntime>()),
    m_gameSettings(new CGameSettings()),
    m_agentInput(std::make_unique<CAgentInput>(peripheralManager, inputManager)),
    m_videoShaders(std::make_unique<SHADER::CShaderPresetFactory>(addons))
{
  // Load the add-ons from the database asynchronously
  m_initializationTask =
      std::async(std::launch::async, []() { CGameUtils::UpdateInstallableAddons(); });
}

CGameServices::~CGameServices() = default;

void CGameServices::Initialize()
{
  // Update game extensions
  m_fileExtensionProvider.RegisterGameExtensions(CGameUtils::GetGameExtensions());
}

void CGameServices::Deinitialize()
{
}

ControllerPtr CGameServices::GetController(const std::string& controllerId)
{
  return m_controllerManager.GetController(controllerId);
}

ControllerPtr CGameServices::GetDefaultController()
{
  return m_controllerManager.GetDefaultController();
}

ControllerPtr CGameServices::GetDefaultKeyboard()
{
  return m_controllerManager.GetDefaultKeyboard();
}

ControllerPtr CGameServices::GetDefaultMouse()
{
  return m_controllerManager.GetDefaultMouse();
}

ControllerVector CGameServices::GetControllers()
{
  return m_controllerManager.GetControllers();
}

std::string CGameServices::TranslateFeature(const std::string& controllerId,
                                            const std::string& featureName)
{
  return m_controllerManager.TranslateFeature(controllerId, featureName);
}

void CGameServices::OnAddonRepoInstalled()
{
  CGameUtils::UpdateInstallableAddons();

  // Update game extensions
  CServiceBroker::GetFileExtensionProvider().RegisterGameExtensions(
      CGameUtils::GetGameExtensions());
}

void CGameServices::StartPlaySession(const std::string& gamePath, const std::string& gameClient)
{
  std::lock_guard lock(m_playSessionMutex);
  m_playSessionPath = gamePath;
  m_playSessionClient = gameClient;
  m_playSessionStart = std::chrono::steady_clock::now();
}

void CGameServices::EndPlaySession()
{
  std::string gamePath;
  std::chrono::steady_clock::time_point started;
  {
    std::lock_guard lock(m_playSessionMutex);
    if (m_playSessionPath.empty())
      return;
    gamePath = std::move(m_playSessionPath);
    m_playSessionPath.clear();
    started = m_playSessionStart;
    m_endedSessionPath = gamePath;
    m_endedSessionClient = std::move(m_playSessionClient);
    m_playSessionClient.clear();
  }

  const auto seconds =
      std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - started)
          .count();
  if (seconds <= 0)
    return;

  if (CGameDatabase library; library.Open())
    library.AddPlayTime(gamePath, static_cast<unsigned int>(seconds));
}

void CGameServices::RecordHighScores()
{
  std::string gamePath;
  std::string gameClient;
  {
    std::lock_guard lock(m_playSessionMutex);
    gamePath = std::move(m_endedSessionPath);
    gameClient = std::move(m_endedSessionClient);
    m_endedSessionPath.clear();
    m_endedSessionClient.clear();
  }
  CGameHighScores::Record(gamePath, gameClient);
}

void CGameServices::MarkPlayingGameCompleted()
{
  std::string gamePath;
  {
    std::lock_guard lock(m_playSessionMutex);
    gamePath = m_playSessionPath;
  }
  if (gamePath.empty())
    return;

  if (CGameDatabase library; library.Open())
    library.SetCompletedForFile(gamePath);
}

void CGameServices::MarkPlayingGameBeaten()
{
  std::string gamePath;
  {
    std::lock_guard lock(m_playSessionMutex);
    gamePath = m_playSessionPath;
  }
  if (gamePath.empty())
    return;

  if (CGameDatabase library; library.Open())
    library.SetBeatenForFile(gamePath);
}
