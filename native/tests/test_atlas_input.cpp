// Exercise the shipping ImGui overlay with real press/drag/release events.
// No monitor, adapter, or renderer is required for input/layout regression tests.
#include "westgate/GameHud.hpp"
#include <cstdio>
#include <filesystem>
using namespace westgate;
#define CHECK(expr)                                                                  \
  do {                                                                               \
    if (!(expr)) {                                                                   \
      std::fprintf(stderr, "Atlas input check failed at %d: %s\n", __LINE__, #expr); \
      return 1;                                                                      \
    }                                                                                \
  } while (0)
int main() {
  WorldData w;
  CHECK(w.loadFromDirectory((std::filesystem::path(WESTGATE_SOURCE_ROOT) / "native/assets/world").string()));
  GameSession s;
  s.init(w, nullptr, nullptr);
  s.clearMapPin();
  PlayerController player;
  WgpuContext noDevice;
  HudUiState ui;
  ImGui::CreateContext();
  auto& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.DisplaySize = {1200, 740};
  io.DeltaTime = 1.f / 60.f;
  io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
  auto* font = io.Fonts->AddFontDefault();
  const auto icons = std::filesystem::path(WESTGATE_SOURCE_ROOT) / "native/assets/fonts/AtlasSymbols.ttf";
  ui.fonts.atlasSymbols = io.Fonts->AddFontFromFileTTF(icons.string().c_str(), 20.f);
  CHECK(ui.fonts.atlasSymbols && ui.fonts.atlasSymbols->IsGlyphInFont(0xe000) &&
        ui.fonts.atlasSymbols->IsGlyphInFont(0xe001));  // bundled house and dumbbell, no OS fallback
  unsigned char* data;
  int width, height;
  io.Fonts->GetTexDataAsRGBA32(&data, &width, &height);
  ui.fonts.body = ui.fonts.mono = ui.fonts.heading = ui.fonts.title = font;
  ui.screen = AppScreen::InGame;
  ui.showFullMap = true;
  ui.mapZoom = 3;
  ui.mapPanWorld = {-542, 430};
  auto frame = [&] {
    ImGui::NewFrame();
    drawWestgateFullMapModal(ui, s, player, w, noDevice, nullptr, 0);
    ImGui::Render();
  };
  auto move = [&](float x, float y) {
    io.AddMousePosEvent(x, y);
    frame();
  };
  auto button = [&](int b, bool down) {
    io.AddMouseButtonEvent(b, down);
    frame();
  };
  auto click = [&](int b, float x, float y) {
    move(x, y);
    button(b, true);
    button(b, false);
  };
  frame();
  frame();
  click(0, 970, 36);
  CHECK(!ui.mapRelief);
  click(1, 447, 387);
  CHECK(s.hasMapPin() && std::abs(s.gpsWaypoint().x + 542) < .1f && std::abs(s.gpsWaypoint().z - 430) < .1f);
  auto pin = s.gpsWaypoint();
  auto focus = ui.mapPanWorld;
  click(0, 1043, 36);
  CHECK(ui.mapRelief && ui.mapPanWorld == focus && ui.mapZoom == 3 && s.gpsWaypoint() == pin);
  s.clearMapPin();
  click(1, 447, 387);
  CHECK(glm::distance(pin, s.gpsWaypoint()) < .1f);
  const float angle = ui.mapBearing;
  button(1, true);
  move(494, 387);
  button(1, false);
  CHECK(std::abs(ui.mapBearing - angle) > .01f && s.gpsWaypoint() == pin);
  button(0, true);
  move(448, 415);
  button(0, false);
  CHECK(ui.mapPanWorld != focus);
  io.AddMouseWheelEvent(0, 1);
  frame();
  CHECK(ui.mapZoom > 3);
  ui.mapPanWorld = {s.gymFloorCenter().x, s.gymFloorCenter().z};
  ui.mapZoom = 6;
  frame();
  click(0, 447, 372);
  CHECK(ui.mapSelection.source == PlaceSource::Gym);
  click(1, 447, 372);
  CHECK(s.hasMapPin() && s.gpsWaypoint() == s.gymFloorCenter() && s.gpsLabel() == "Ironworks Athletic Club");
  click(0, 970, 36);
  CHECK(!ui.mapRelief && ui.mapSelection.source == PlaceSource::Gym);
  click(0, 186, 721);
  CHECK(ui.mapZoom == 1 && ui.mapPanWorld == glm::vec2(0));
  click(1, 5, 388);
  CHECK(s.gpsWaypoint() == s.gymFloorCenter());  // outside surveyed bounds
  click(0, 1147, 36);
  CHECK(!ui.showFullMap && ui.requestEngageMouseCapture);
  shutdownWestgateMapAtlas();
  ImGui::DestroyContext();
  std::puts("Atlas input OK: toggle, pick, pan, orbit, zoom, inspect, route to gym, fit, close.");
}
