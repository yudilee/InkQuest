// CsVm.h - ChoiceScript bytecode machine for .vnpack v2.
//
// The VM owns no policy: every visible effect goes through Callbacks so the same
// code can drive the e-ink reader (rendering into the frame budget) and the host
// tracer that is compared byte-for-byte against the Python reference in cs-poma.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "VnPack2.h"

namespace vnp2 {

struct Callbacks {
  // Return false to abort the run.
  std::function<bool(const std::string& text)> onSay;
  std::function<void()> onPage;
  // Options that are visible after condition filtering. `selectable[i]` is false
  // for disable_reuse entries, which must render greyed out but not be picked.
  std::function<int(const std::vector<std::string>& options,
                    const std::vector<bool>& selectable)> onChoice;
  std::function<void(const std::string& scene)> onScene;
  std::function<void(const std::string& kind, const std::string& arg)> onUnsupported;
  std::function<void(const std::string& prompt)> onInput;  // returns nothing: input is
                                                          // not supported yet
};

class Vm {
 public:
  Vm(Pack2& pack, Callbacks cb);

  // Starts at `sceneName`; a successful run returns true with `finished` set when
  // the game ended rather than the step budget ran out. Blocks on callbacks, used
  // by the host tracer.
  bool run(const std::string& sceneName, uint32_t maxSteps, bool* finished, std::string* err);

  // Pull mode for the reader activity: the VM never blocks. It stops at screen
  // boundaries and the activity renders whatever is pending, so the firmware's
  // own render task owns the panel.
  void setInteractive(bool on) { interactive_ = on; }
  bool beginGame(const std::string& sceneName, std::string* err);
  bool advance(uint32_t maxSteps, bool* finished, std::string* err);
  const std::string& screenText() const { return screen_; }
  void clearScreenText() {
    screen_.clear();
    choicesReady_ = false;
    chart_.clear();
    chartReady_ = false;
    imageIdx_ = -1;
    imageAlign_ = 0;
  }
  bool hasChoices() const { return choicesReady_; }
  // True when a screen is already prepared (e.g. right after loadState).
  bool hasPendingScreen() const {
    return !screen_.empty() || choicesReady_ || chartReady_ || imageIdx_ >= 0;
  }

  bool hasImage() const { return imageIdx_ >= 0; }
  int32_t pendingImage() const { return imageIdx_; }
  uint8_t pendingImageAlign() const { return imageAlign_; }
  void clearImage() {
    imageIdx_ = -1;
    imageAlign_ = 0;
  }

  // choicescript_stats overlay: runs stats scene sharing vars_ and restores story on exit.
  bool hasStatsScene() const;
  bool inStats() const { return statsActive_; }
  std::string currentSceneName() const;
  bool enterStats(std::string* err);
  bool exitStats();

  // *input_text / *input_number: the machine stops and hands the editor to the
  // activity, which writes the value back through submitInput().
  struct InputRequest {
    bool numeric = false;
    uint32_t varIndex = 0;
    std::string varName;
    std::string prompt;  // the narration that asked the question
    double min = 0;
    double max = 100;
  };
  bool hasInput() const { return inputReady_; }
  const InputRequest& input() const { return input_; }
  bool submitInput(const std::string& text, std::string* err);
  void cancelInput();

  // *stat_chart: a screen of bars (percent / opposed_pair / text / inline banner rows).
  struct ChartEntry {
    enum Kind : uint8_t { kPercent, kOpposed, kText, kBanner } kind = kPercent;
    bool opposed = false;
    std::string label, left, right, textValue;
    double value = 0;  // 0..100 for kPercent / kOpposed
    int32_t imageIdx = -1;
    uint8_t align = 0;
  };
  bool hasChart() const { return chartReady_; }
  const std::vector<ChartEntry>& chart() const { return chart_; }
  void clearChart() { chartReady_ = false; chart_.clear(); }
  const std::vector<std::string>& choices() const { return shown_; }
  const std::vector<bool>& choicesSelectable() const { return sel_; }
  bool pickOption(uint32_t visibleIndex, std::string* err);

  // Save/restore: everything the machine needs to continue mid-story (variables,
  // position, gosub stack, choice-reuse bookkeeping). The pack itself is not
  // stored; callers key the file to the pack they opened.
  using SaveWriteFn = std::function<bool(const void* data, size_t len)>;
  using SaveReadFn = std::function<size_t(void* data, size_t maxLen)>;
  bool saveStateTo(const SaveWriteFn& writeFn) const;
  bool loadStateFrom(const SaveReadFn& readFn, std::string* err);
  std::string saveState() const;
  bool loadState(const std::string& blob, std::string* err);
  // Header-only check, so the activity can decide whether to offer "Continue"
  // before a machine exists without reading the entire save into RAM.
  static bool saveHeaderMatchesPack(const uint8_t* hdr, size_t len, const Pack2& pack, std::string* err);
  static bool saveMatchesPack(const std::string& blob, const Pack2& pack, std::string* err);
  static bool readSaveMeta(const SaveReadFn& readFn, const Pack2& pack,
                           std::string* sceneNameOut, std::string* err);

  // Deterministic RNG so host traces reproduce; the device can swap this out.
  void setSeed(uint64_t seed) { rng_ = seed ? seed : 1; }

  const std::string& lastError() const { return err_; }
  uint32_t unsupportedCount() const { return unsupported_; }

 private:
  bool step(bool* done, std::string* err);
  bool advanceScene(bool* done, std::string* err);
  bool eval(uint32_t off, Value* out, std::string* err);
  bool truth(uint32_t off, bool* out, std::string* err);
  bool enterScene(uint32_t sceneIdx, uint32_t labelStr, std::string* err);
  int randBetween(int lo, int hi);

  // *temp_array base count default: sparse slots keyed "base[index]".
  struct ArrayDef {
    uint32_t count = 0;
    Value def;
  };
  std::vector<std::pair<std::string, ArrayDef>> arrays_;
  std::vector<std::pair<std::string, Value>> arrVals_;
  Value* dynSlot(const std::string& name);

  class Store : public VarStore {
   public:
    explicit Store(std::vector<Value>* v, Vm* vm) : v_(v), vm_(vm) {}
    Value* get(uint32_t index) override {
      return index < v_->size() ? &(*v_)[index] : nullptr;
    }
    Value* byName(const std::string& name) override { return vm_->dynSlot(name); }
   private:
    std::vector<Value>* v_;
    Vm* vm_;
  };

  Pack2& pack_;
  Callbacks cb_;
  std::vector<Value> vars_;
  Store store_;
  std::vector<Opt> opts_;
  std::string err_;

  // Satu bingkai per *gosub/*gosub_scene: posisi kembali + argumen yang dikirim
  // (dipakai *params di subrutin).
  struct Frame {
    uint32_t scene = 0, pc = 0;
    std::vector<Value> args;
  };
  std::vector<Frame> callStack_;
  std::vector<Value> pendingArgs_;  // diisi OP_PUSH_ARG sebelum gosub
  bool bindParams(uint32_t nameListStr, std::string* err);
  std::vector<std::pair<uint32_t, uint32_t>> used_;       // (choicePc, optionIdx)
  uint32_t scene_ = 0, pc_ = 0;
  // Pull-mode state: pending screen text, and the choice waiting to be picked.
  bool interactive_ = false, yielded_ = false, choicesReady_ = false;
  std::string screen_;
  std::vector<std::string> shown_;
  std::vector<bool> sel_;
  std::vector<uint32_t> optIdx_, target_;
  uint32_t choicePc_ = 0;
  bool inputReady_ = false;
  InputRequest input_;
  bool chartReady_ = false;
  std::vector<ChartEntry> chart_;
  int32_t imageIdx_ = -1;
  uint8_t imageAlign_ = 0;
  uint64_t rng_ = 1;
  uint32_t unsupported_ = 0;
  uint32_t steps_ = 0;
  bool silent_ = false;   // true while priming startup.scene: no callbacks
  bool statsActive_ = false;

  struct StorySnapshot {
    uint32_t scene = 0, pc = 0, choicePc = 0;
    std::string screen;
    std::vector<std::string> shown;
    std::vector<bool> sel;
    std::vector<uint32_t> optIdx, target;
    bool choicesReady = false, chartReady = false;
    std::vector<ChartEntry> chart;
    int32_t imageIdx = -1;
    uint8_t imageAlign = 0;
    std::vector<Frame> callStack;
    std::vector<Value> pendingArgs;
  };
  std::unique_ptr<StorySnapshot> savedStory_;
};

}  // namespace vnp2
