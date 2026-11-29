#pragma once
#include "westgate/AudioEngine.hpp"
#include "westgate/GameSession.hpp"
#include "westgate/GameSettings.hpp"
#include "westgate/PhoneOs.hpp"
#include "westgate/PhysicsWorld.hpp"
#include "westgate/PlayerController.hpp"
#include "westgate/UiTheme.hpp"
#include "westgate/WgpuContext.hpp"
#include "westgate/WorldData.hpp"
#include "westgate/WorldRenderer.hpp"
#include <glm/glm.hpp>
#include <string>

namespace westgate {

enum class AppScreen : uint8_t {
  MainMenu = 0,
  InGame = 1,
  Paused = 2,
};

struct HudUiState {
  AppScreen screen = AppScreen::MainMenu;
  bool showSettings = false;
  int settingsTab = 0;    // 0=Display, 1=Graphics, 2=Controls, 3=Audio, 4=Keybindings
  int menuDossierTab = 0; // 0=Overview, 1=Contracts (CH 00-09), 2=Upgrades & Stats, 3=Operator & Fleet, 4=World Intel

  bool devMode = false;       // Strictly opt-in (--dev); shipping AAA client has zero debug chrome
  bool showTelemetry = false; // Off by default
  bool showPhone = false;
  bool instantPhoneSlide = false;
  bool mouseCaptured = false;
  PhoneOsState phoneOs{};

  // Full-Screen Interactive Westgate Bay Topographic & Bathymetric Map [M]
  bool showFullMap = false;
  float mapZoom = 1.0f;
  glm::vec2 mapPanWorld{0.0f, 0.0f};
  int mapLayerFilter = 0;  // 0=All, 1=Contracts, 2=Properties & Shops, 3=Activities
  int mapSelectedKind = 0; // 0=None, 1=StoryChapter, 2=Apartment, 3=Shop, 4=Teleport, 5=SpeedTrap, 6=Race
  int mapSelectedIdx = -1;

  // Hold [TAB] 6-Sector Radial Tactical Weapon Wheel
  bool showWeaponWheel = false;
  int weaponWheelHoverSlot = -1;
  glm::vec2 weaponWheelCursorOffset{0.0f, 0.0f};

  // Westgate Customs Garage & Viktor's Iron Pit Bookie UI State
  int garageTab = 0;       // 0=Paint & Finish, 1=Stage Tuning & Repair, 2=Personal Fleet
  int bookieTab = 0;       // 0=Live AI Fight Card, 1=Step Into Cage
  int bookieMatchIdx = 0;
  int bookiePickCorner = 0; // 0=Red, 1=Blue
  int bookieWager = 150;
  bool bookieQuickKo = false;
  int bookieSelfTier = 1;
  int bookieSelfWager = 0;

  // Save metadata displayed on Main Menu "CONTINUE OPERATION" blade
  bool saveFileExists = false;
  int savedStoryStep = 0;
  int savedCashUsd = 0;
  std::string saveStatusBanner;
  float saveStatusTimer = 0.0f;

  // One-shot requests handled cleanly by main client loop
  bool requestQuitApp = false;
  bool requestApplySettings = false;
  bool requestEngageMouseCapture = false;
  bool requestNewCampaign = false;
  bool requestLoadSave = false;

  std::string savePath = "westgate_save.json";
  std::string settingsPath = "westgate_settings.json";
  UiFontSet fonts{};
};

void drawWestgateHud(
  HudUiState& ui,
  GameSettings& settings,
  GameSession& session,
  PlayerController& player,
  const PhysicsWorld& physics,
  const WorldData& world,
  const WgpuContext& gpu,
  const RenderTelemetry& telemetry,
  AudioEngine* audio,
  float fps,
  float elapsedSec
);

// Modular Browser-Parity Overlays implemented in WestgateMapAndOverlays.cpp
void shutdownWestgateMapAtlas();

void drawWestgateFullMapModal(
  HudUiState& ui,
  GameSession& session,
  PlayerController& player,
  const WorldData& world,
  const WgpuContext& gpu,
  AudioEngine* audio,
  float elapsedSec
);

void drawRotatingRadarMinimap(
  HudUiState& ui,
  const GameSession& session,
  const PlayerController& player,
  const WorldData& world,
  const WgpuContext& gpu,
  float elapsedSec
);

void drawWeaponWheelOverlay(
  HudUiState& ui,
  const GameSession& session
);

void drawGarageStudioOverlay(
  HudUiState& ui,
  GameSession& session,
  PlayerController& player,
  const WorldData& world,
  AudioEngine* audio
);

void drawFightPitBookieOverlay(
  HudUiState& ui,
  GameSession& session,
  const WorldData& world,
  AudioEngine* audio
);

void drawBinocularsHudOverlay(
  const HudUiState& ui,
  const GameSession& session,
  const PlayerController& player,
  const PhysicsWorld& physics
);

void drawMenuDossierPanel(
  HudUiState& ui,
  GameSession& session,
  PlayerController& player,
  const WorldData& world,
  AudioEngine* audio,
  bool isPauseMenu
);

} // namespace westgate
