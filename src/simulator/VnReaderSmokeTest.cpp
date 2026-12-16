#ifdef SIMULATOR
#include "VnReaderSmokeTest.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <Logging.h>

#include <cstdlib>
#include <cstring>
#include <memory>

#include "MappedInputManager.h"
#include "activities/ActivityManager.h"
#include "activities/reader/VnReader2Activity.h"
#include "activities/reader/VnReaderActivity.h"

extern ActivityManager activityManager;
extern GfxRenderer renderer;
extern MappedInputManager mappedInputManager;

namespace {

constexpr char kV1Pack[] = "/books/vn1_smoke.vnpack";
constexpr char kV1Save[] = "/books/vn1_smoke.sav";
constexpr char kV2Pack[] = "/books/vn2_smoke.vnpack";
constexpr char kV2Save[] = "/books/vn2_smoke.vnpack.sav";

bool hasMagic(const char* path, const char* magic) {
  HalFile f;
  if (!Storage.openFileForRead("VN", path, f)) return false;
  uint8_t got[4] = {};
  const int n = f.read(got, sizeof(got));
  f.close();
  return n == 4 && std::memcmp(got, magic, 4) == 0;
}

}  // namespace

// Friend of both readers (see #ifdef SIMULATOR in their headers) so the smoke
// test can assert internal story state after driving the public input path.
class VnReaderSmokeTest {
 public:
  static void tick() {
    mappedInputManager.simulatorClearInputFrame();
    switch (step_) {
      case 0:
        if (millis() < 1500 || !activityManager.isCurrentActivityNamed("Home")) return;
        Storage.remove(kV1Save);
        Storage.remove(kV2Save);
        activityManager.replaceActivity(std::make_unique<VnReaderActivity>(renderer, mappedInputManager, kV1Pack));
        step_ = 1;
        return;

      case 1: {
        if (!activityManager.isCurrentActivityNamed("VnReader")) return;
        auto& reader = v1();
        if (millis() < reader.inputReadyAt_) return;
        press(MappedInputManager::Button::Confirm);
        step_ = 2;
        return;
      }
      case 2: {
        release();
        auto& reader = v1();
        require(reader.mode_ == VnReaderActivity::UiMode::kStory, "v1 did not enter story mode");
        require(reader.storyStarted_, "v1 story did not start");
        require(reader.text_.find("VN smoke works.") != std::string::npos, "v1 first line missing");
        press(MappedInputManager::Button::Confirm);
        step_ = 3;
        return;
      }
      case 3: {
        release();
        require(v1().text_.find("Second line.") != std::string::npos, "v1 did not advance to second line");
        press(MappedInputManager::Button::Confirm);
        step_ = 4;
        return;
      }
      case 4: {
        release();
        auto& reader = v1();
        require(reader.ev_.kind == vnp::Event::kMenu && reader.ev_.choices.size() == 1, "v1 choice menu missing");
        press(MappedInputManager::Button::Confirm);
        step_ = 5;
        return;
      }
      case 5: {
        release();
        require(v1().text_.find("Choice taken.") != std::string::npos, "v1 choice did not run");
        activityManager.goHome();
        step_ = 6;
        return;
      }
      case 6:
        if (!activityManager.isCurrentActivityNamed("Home")) return;
        require(hasMagic(kV1Save, "VNsv"), "v1 save missing or invalid");
        activityManager.replaceActivity(std::make_unique<VnReader2Activity>(renderer, mappedInputManager, kV2Pack));
        step_ = 7;
        return;

      case 7: {
        if (!activityManager.isCurrentActivityNamed("VnReader2")) return;
        auto& reader = v2();
        if (millis() < reader.inputReadyAt_) return;
        press(MappedInputManager::Button::Confirm);
        step_ = 8;
        return;
      }
      case 8: {
        release();
        auto& reader = v2();
        require(reader.mode_ == VnReader2Activity::UiMode::kStory, "v2 did not enter story mode");
        require(reader.storyStarted_, "v2 story did not start");
        require(reader.sayText_.find("Welcome to the VN smoke test.") != std::string::npos, "v2 first line missing");
        // A ChoiceScript screen accumulates narration up to the next choice.
        require(reader.options_.size() == 2 && reader.options_[0] == "Continue", "v2 choice options missing");
        press(MappedInputManager::Button::Confirm);
        step_ = 9;
        return;
      }
      case 9: {
        release();
        auto& reader = v2();
        require(reader.options_.empty(), "v2 choice did not apply");
        require(reader.sayText_.find("Helper scene reached.") != std::string::npos,
                "v2 gosub_scene did not run helper scene");
        require(reader.vm_ && reader.vm_->currentSceneName() == "helper", "v2 did not switch scenes for gosub_scene");
        activityManager.goHome();
        step_ = 10;
        return;
      }
      case 10:
        if (!activityManager.isCurrentActivityNamed("Home")) return;
        require(hasMagic(kV2Save, "VN2S"), "v2 save missing or invalid");
        activityManager.replaceActivity(std::make_unique<VnReader2Activity>(renderer, mappedInputManager, kV2Pack));
        step_ = 11;
        return;

      case 11: {
        if (!activityManager.isCurrentActivityNamed("VnReader2")) return;
        auto& reader = v2();
        require(reader.haveSave_, "v2 did not detect its save");
        if (millis() < reader.inputReadyAt_) return;
        press(MappedInputManager::Button::Confirm);
        step_ = 12;
        return;
      }
      case 12: {
        release();
        auto& reader = v2();
        require(reader.storyStarted_ && reader.mode_ == VnReader2Activity::UiMode::kStory,
                "v2 continue did not resume story");
        // The save was made when the choice screen appeared; the later helper
        // text was never written back because the story had already finished.
        require(
            reader.sayText_.find("Welcome to the VN smoke test.") != std::string::npos && reader.options_.size() == 2,
            "v2 continue did not restore the saved choice screen");
        activityManager.goHome();
        step_ = 13;
        return;
      }
      case 13:
        if (!activityManager.isCurrentActivityNamed("Home")) return;
        LOG_INF("SMOKE", "Simulator smoke test passed: VN readers");
        std::_Exit(0);
    }
  }

 private:
  static void require(const bool condition, const char* message) {
    if (condition) return;
    LOG_ERR("SMOKE", "VN readers: %s", message);
    std::_Exit(1);
  }
  static VnReaderActivity& v1() {
    auto* activity = activityManager.simulatorCurrentActivity();
    require(activity != nullptr, "no current v1 activity");
    return *static_cast<VnReaderActivity*>(activity);
  }
  static VnReader2Activity& v2() {
    auto* activity = activityManager.simulatorCurrentActivity();
    require(activity != nullptr, "no current v2 activity");
    return *static_cast<VnReader2Activity*>(activity);
  }
  static void press(MappedInputManager::Button button) {
    auto* activity = activityManager.simulatorCurrentActivity();
    require(activity != nullptr, "no activity to press");
    mappedInputManager.simulatorInjectPress(button);
    activity->loop();
    mappedInputManager.simulatorClearInputFrame();
    pending_ = button;
    hasPending_ = true;
  }
  static void release() {
    auto* activity = activityManager.simulatorCurrentActivity();
    require(activity != nullptr, "no activity to release");
    require(hasPending_, "no pending press to release");
    mappedInputManager.simulatorInjectRelease(pending_);
    activity->loop();
    mappedInputManager.simulatorClearInputFrame();
    hasPending_ = false;
  }

  static inline int step_ = 0;
  static inline bool hasPending_ = false;
  static inline MappedInputManager::Button pending_ = MappedInputManager::Button::Confirm;
};

void runVnReaderSmokeTestTick() { VnReaderSmokeTest::tick(); }

#endif
