/*
 *  Copyright (C) 2017-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "controllers/ControllerTypes.h"

#include <chrono>
#include <future>
#include <memory>
#include <mutex>
#include <string>

class CFileExtensionProvider;
class CInputManager;

namespace ADDON
{
class CAddonMgr;
} // namespace ADDON

namespace PERIPHERALS
{
class CPeripherals;
}

namespace KODI
{
namespace RETRO
{
class CGUIGameRenderManager;
}

namespace SHADER
{
class CShaderPresetFactory;
}

namespace GAME
{
class CAchievementRuntime;
class CAgentInput;
class CControllerManager;
class CGameSettings;

/*!
 * \ingroup games
 */
class CGameServices
{
public:
  CGameServices(CControllerManager& controllerManager,
                RETRO::CGUIGameRenderManager& renderManager,
                PERIPHERALS::CPeripherals& peripheralManager,
                CInputManager& inputManager,
                ADDON::CAddonMgr& addons,
                CFileExtensionProvider& fileExtensionProvider);
  ~CGameServices();

  // Lifecycle functions
  void Initialize();
  void Deinitialize();

  ControllerPtr GetController(const std::string& controllerId);
  ControllerPtr GetDefaultController();
  ControllerPtr GetDefaultKeyboard();
  ControllerPtr GetDefaultMouse();
  ControllerVector GetControllers();

  /*!
   * \brief Start timing a game, so that the library can be told how long it
   *        was played for
   *
   * The player is closed more than once for a single game, so the timing is
   * owned here: the first close records the session and the rest find nothing
   * to record.
   */
  void StartPlaySession(const std::string& gamePath, const std::string& gameClient);

  //! \brief Record the time played and forget the session, if one is open
  void EndPlaySession();

  /*!
   * \brief Keep the high scores of the game whose session ended last
   *
   * Called once the game client has unloaded the game, which is when an
   * arcade emulator writes its scores out.
   */
  void RecordHighScores();

  //! \brief Mark the game being played completed in the library, if it is in it
  void MarkPlayingGameCompleted();

  //! \brief Mark the game being played beaten in the library, if it is in it
  void MarkPlayingGameBeaten();

  /*!
   * \brief Translate a feature on a controller into its localized name
   *
   * \param controllerId The controller ID that the feature belongs to
   * \param featureName The feature name
   *
   * \return The localized feature name, or empty if the controller or feature
   *         doesn't exist
   */
  std::string TranslateFeature(const std::string& controllerId, const std::string& featureName);

  CAchievementRuntime& AchievementRuntime() { return *m_achievementRuntime; }

  CGameSettings& GameSettings() { return *m_gameSettings; }

  RETRO::CGUIGameRenderManager& GameRenderManager() { return m_gameRenderManager; }

  CAgentInput& AgentInput() { return *m_agentInput; }

  SHADER::CShaderPresetFactory& VideoShaders() { return *m_videoShaders; }

  /*!
   * \brief Called when an add-on repo is installed
   *
   * If the repo contains game add-ons, it can introduce new file extensions
   * to the list of known game extensions.
   *
   * Static because repository add-ons can be installed by the startup
   * migration job, before game services are created.
   */
  static void OnAddonRepoInstalled();

private:
  // Construction parameters
  CControllerManager& m_controllerManager;
  RETRO::CGUIGameRenderManager& m_gameRenderManager;
  CFileExtensionProvider& m_fileExtensionProvider;

  std::mutex m_playSessionMutex;
  std::string m_playSessionPath;
  std::string m_playSessionClient;
  std::string m_endedSessionPath;
  std::string m_endedSessionClient;
  std::chrono::steady_clock::time_point m_playSessionStart;

  // Game services
  std::unique_ptr<CAchievementRuntime> m_achievementRuntime;
  std::unique_ptr<CGameSettings> m_gameSettings;
  std::unique_ptr<CAgentInput> m_agentInput;
  std::unique_ptr<SHADER::CShaderPresetFactory> m_videoShaders;

  // Game threads
  std::future<void> m_initializationTask;
};
} // namespace GAME
} // namespace KODI
