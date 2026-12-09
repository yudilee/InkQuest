// VnVm.cpp - .vnpack v1 interpreter loop.
#include "VnVm.h"

namespace vnp {

bool VM::choiceVisible(const Choice& c) const {
  if (c.op == kCondNone || c.varId == 0xFFFF) return true;
  const int32_t v = var(c.varId);
  const int32_t t = c.val;
  switch (c.op) {
    case kCondEq: return v == t;
    case kCondNe: return v != t;
    case kCondLt: return v < t;
    case kCondGe: return v >= t;
    case kCondGt: return v > t;
    case kCondLe: return v <= t;
    default: return false;
  }
}

Event VM::step(std::string* err) {
  Event ev;
  uint32_t guard = 0;
  for (;;) {
    if (++guard > kBudget) {
      if (err) *err = "instruction budget exhausted (infinite loop?)";
      ev.kind = Event::kEnd;
      return ev;
    }
    if (pc_ >= pack_.codeCount()) {
      ev.kind = Event::kEnd;
      ev.frame = frame_;
      if (err) *err = "pc out of range";
      return ev;
    }
    Insn in{};
    if (!pack_.readInsn(pc_++, in)) {
      ev.kind = Event::kEnd;
      ev.frame = frame_;
      if (err) *err = "cannot read instruction";
      return ev;
    }

    switch (in.op) {
      case kSay:
        ev.kind = Event::kSay;
        ev.who = in.a;
        ev.text = in.b;
        ev.frame = frame_;
        ev.pc = pc_ - 1;
        return ev;

      case kFrame:
        frame_ = static_cast<int>(in.b);
        continue;

      case kSet:
        setVar(in.a, s16(in.b));
        continue;

      case kAdd:
        setVar(in.a, var(in.a) + s16(in.b));
        continue;

      case kJump:
        pc_ = in.b;
        continue;

      case kJz:
        if (var(in.a) == 0) pc_ = in.b;
        continue;

      case kJnz:
        if (var(in.a) != 0) pc_ = in.b;
        continue;

      case kJeq:
        if (var(in.a) == static_cast<int32_t>(in.b & 0xFFFF)) pc_ = in.b >> 16;
        continue;

      case kJne:
        if (var(in.a) != static_cast<int32_t>(in.b & 0xFFFF)) pc_ = in.b >> 16;
        continue;

      case kJlt:
        if (var(in.a) < static_cast<int32_t>(in.b & 0xFFFF)) pc_ = in.b >> 16;
        continue;

      case kJge:
        if (var(in.a) >= static_cast<int32_t>(in.b & 0xFFFF)) pc_ = in.b >> 16;
        continue;

      case kJgt:
        if (var(in.a) > static_cast<int32_t>(in.b & 0xFFFF)) pc_ = in.b >> 16;
        continue;

      case kJle:
        if (var(in.a) <= static_cast<int32_t>(in.b & 0xFFFF)) pc_ = in.b >> 16;
        continue;

      case kCall:
        if (callStack_.size() >= static_cast<size_t>(kMaxCallDepth)) {
          if (err) *err = "call depth exceeded";
          ev.kind = Event::kEnd;
          return ev;
        }
        callStack_.push_back(pc_);
        pc_ = in.b;
        continue;

      case kRet:
        if (callStack_.empty()) {
          ev.kind = Event::kEnd;
          ev.frame = frame_;
          ev.pc = pc_ - 1;
          return ev;
        }
        pc_ = callStack_.back();
        callStack_.pop_back();
        continue;

      case kMenu: {
        const uint32_t first = in.b >> 16;
        const uint32_t count = in.b & 0xFFFF;
        ev.kind = Event::kMenu;
        ev.prompt = in.a;
        ev.frame = frame_;
        ev.pc = pc_ - 1;
        for (uint32_t i = first; i < first + count && i < pack_.choiceCount(); ++i) {
          Choice c{};
          if (pack_.readChoice(i, c) && choiceVisible(c)) {
            ev.choices.push_back(MenuChoice{static_cast<int>(i), c.text});
          }
        }
        return ev;
      }

      case kNop:
        continue;

      case kHalt:
        ev.kind = Event::kEnd;
        ev.frame = frame_;
        ev.pc = pc_ - 1;
        return ev;

      default:
        if (err) *err = "unknown opcode " + std::to_string(in.op);
        ev.kind = Event::kEnd;
        return ev;
    }
  }
}

void VM::choose(int visibleIndex, const Event& menu) {
  if (visibleIndex < 0 || visibleIndex >= static_cast<int>(menu.choices.size())) return;
  const int idx = menu.choices[visibleIndex].index;
  Choice c{};
  if (pack_.readChoice(static_cast<uint32_t>(idx), c)) {
    pc_ = c.target;
  }
}

}  // namespace vnp
