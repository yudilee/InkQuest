// VnVm.h - the .vnpack v1 interpreter for the device build.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "VnPack.h"

namespace vnp {

constexpr int kMaxCallDepth = 16;
constexpr uint32_t kBudget = 200000;

struct MenuChoice {
  int index;
  uint32_t text;
};

struct Event {
  enum Kind { kSay, kMenu, kEnd } kind = kEnd;
  uint32_t who = 0;
  uint32_t text = 0;
  uint32_t prompt = 0;
  int frame = -1;
  uint32_t pc = 0;
  std::vector<MenuChoice> choices;
};

class VM {
 public:
  explicit VM(const Pack& pack) : pack_(pack) { vars_.assign(1, 0); }

  void setVarCount(size_t n) { vars_.assign(n ? n : 1, 0); }

  Event step(std::string* err);
  void choose(int visibleIndex, const Event& menu);
  bool choiceVisible(const Choice& c) const;

  uint32_t pc() const { return pc_; }
  void setPc(uint32_t pc) { pc_ = pc; }
  void setFrame(int f) { frame_ = f; }
  void setVars(const std::vector<int32_t>& vars) {
    vars_ = vars.empty() ? std::vector<int32_t>(1, 0) : vars;
  }
  void setCallStack(const std::vector<uint32_t>& stack) { callStack_ = stack; }
  int frame() const { return frame_; }
  const std::vector<int32_t>& vars() const { return vars_; }
  const std::vector<uint32_t>& callStack() const { return callStack_; }

 private:
  int32_t var(uint16_t id) const { return id < vars_.size() ? vars_[id] : 0; }
  void setVar(uint16_t id, int32_t v) {
    if (id >= vars_.size()) {
      if (id >= 4096u) return;
      vars_.resize(static_cast<size_t>(id) + 1, 0);
    }
    vars_[id] = v;
  }
  static int32_t s16(uint32_t v) {
    return v >= 0x8000u ? static_cast<int32_t>(v) - 0x10000 : static_cast<int32_t>(v);
  }

  const Pack& pack_;
  std::vector<int32_t> vars_;
  std::vector<uint32_t> callStack_;
  uint32_t pc_ = 0;
  int frame_ = -1;
};

}  // namespace vnp
