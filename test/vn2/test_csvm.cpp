// test_csvm.cpp - host regression tests for v2 ChoiceScript VM bug fixes.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "CsVm.h"
#include "VnPack2.h"

namespace {

class MemSource final : public vnp2::Source {
 public:
  explicit MemSource(std::vector<uint8_t> data) : data_(std::move(data)) {}
  uint64_t size() const override { return data_.size(); }
  bool readAt(uint64_t off, void* dst, uint32_t len) override {
    if (off + len > data_.size()) return false;
    if (len) std::memcpy(dst, data_.data() + off, len);
    return true;
  }

 private:
  std::vector<uint8_t> data_;
};

class PackBuilder {
 public:
  struct InsnSpec {
    uint8_t op = 0;
    uint8_t flags = 0;
    uint32_t a = 0;
    uint32_t imm = 0;
    uint32_t imm2 = 0;
  };
  struct OptSpec {
    uint32_t text = 0;
    uint32_t cond = vnp2::kNoExpr;
    uint8_t flags = 0;
    uint32_t target = 0;
  };
  struct SceneSpec {
    uint32_t name = 0;
    uint32_t entry = 0;
  };

  uint32_t addStr(const std::string& s) {
    strs_.push_back(s);
    return uint32_t(strs_.size() - 1);
  }

  uint32_t addVar(const std::string& name) {
    vars_.push_back(addStr(name));
    return uint32_t(vars_.size() - 1);
  }

  uint32_t addExprNum(int32_t val) {
    const uint32_t off = uint32_t(exprs_.size());
    exprs_.push_back(vnp2::kPushNum);
    pushU32(exprs_, uint32_t(val));
    exprs_.push_back(vnp2::kRpnEnd);
    return off;
  }

  uint32_t addExprStr(const std::string& s) {
    const uint32_t strIdx = addStr(s);
    const uint32_t off = uint32_t(exprs_.size());
    exprs_.push_back(vnp2::kPushStr);
    pushU32(exprs_, strIdx);
    exprs_.push_back(vnp2::kRpnEnd);
    return off;
  }

  uint32_t addExprVar(uint32_t varIdx) {
    const uint32_t off = uint32_t(exprs_.size());
    exprs_.push_back(vnp2::kPushVar);
    pushU32(exprs_, varIdx);
    exprs_.push_back(vnp2::kRpnEnd);
    return off;
  }

  uint32_t addInsn(uint8_t op, uint32_t a = 0, uint32_t imm = 0, uint32_t imm2 = 0, uint8_t flags = 0) {
    const uint32_t pc = uint32_t(insns_.size());
    insns_.push_back(InsnSpec{op, flags, a, imm, imm2});
    return pc;
  }

  uint32_t addOpt(uint32_t textStr, uint32_t targetPc, uint8_t flags = 0,
                  uint32_t cond = vnp2::kNoExpr) {
    const uint32_t idx = uint32_t(opts_.size());
    opts_.push_back(OptSpec{textStr, cond, flags, targetPc});
    return idx;
  }

  struct ImageSpec {
    uint32_t name = 0;
    uint16_t w = 0, h = 0;
    uint8_t format = 0;
    uint8_t align = 0;
    std::vector<uint8_t> data;
  };

  uint32_t addImage(const std::string& name, uint16_t w, uint16_t h, uint8_t format,
                    uint8_t align, std::vector<uint8_t> data) {
    const uint32_t idx = uint32_t(images_.size());
    images_.push_back(ImageSpec{addStr(name), w, h, format, align, std::move(data)});
    return idx;
  }

  uint32_t addScene(const std::string& name, uint32_t entryPc, bool inOrder = true) {
    const uint32_t idx = uint32_t(scenes_.size());
    scenes_.push_back(SceneSpec{addStr(name), entryPc});
    if (inOrder) order_.push_back(idx);
    return idx;
  }

  std::vector<uint8_t> build() const {
    constexpr uint32_t kHdrSize = 72;
    const uint32_t insnOff = kHdrSize;
    const uint32_t optOff = insnOff + uint32_t(insns_.size()) * 16;
    const uint32_t exprOff = optOff + uint32_t(opts_.size()) * 16;
    const uint32_t strOff = exprOff + uint32_t(exprs_.size());
    const uint32_t strDataOff = strOff + uint32_t(strs_.size() + 1) * 4;

    std::vector<uint8_t> strData;
    std::vector<uint32_t> strOffsets;
    for (const auto& s : strs_) {
      strOffsets.push_back(uint32_t(strData.size()));
      strData.insert(strData.end(), s.begin(), s.end());
    }
    strOffsets.push_back(uint32_t(strData.size()));

    const uint32_t sceneOff = strDataOff + uint32_t(strData.size());
    const uint32_t varOff = sceneOff + uint32_t(scenes_.size()) * 16;
    const uint32_t orderOff = varOff + uint32_t(vars_.size()) * 12;
    const uint32_t imgHdrOff = images_.empty() ? 0 : (orderOff + uint32_t(order_.size()) * 4);
    uint32_t totalSize = orderOff + uint32_t(order_.size()) * 4;
    if (!images_.empty()) {
      totalSize += 4 + uint32_t(images_.size()) * 20;
      for (const auto& im : images_) totalSize += uint32_t(im.data.size());
    }

    std::vector<uint8_t> out(totalSize, 0);
    std::memcpy(out.data(), "VNPK", 4);
    put16(out.data() + 4, 2);
    put32(out.data() + 8, uint32_t(insns_.size()));
    put32(out.data() + 12, insnOff);
    put32(out.data() + 16, 0);
    put32(out.data() + 20, exprOff);
    put32(out.data() + 24, uint32_t(strs_.size()));
    put32(out.data() + 28, strOff);
    put32(out.data() + 32, uint32_t(strData.size()));
    put32(out.data() + 36, strDataOff);
    put32(out.data() + 40, uint32_t(scenes_.size()));
    put32(out.data() + 44, sceneOff);
    put32(out.data() + 48, uint32_t(vars_.size()));
    put32(out.data() + 52, varOff);
    put32(out.data() + 56, uint32_t(order_.size()));
    put32(out.data() + 60, orderOff);
    put32(out.data() + 64, 0);
    put32(out.data() + 68, imgHdrOff);

    for (size_t i = 0; i < insns_.size(); ++i) {
      uint8_t* p = out.data() + insnOff + i * 16;
      p[0] = insns_[i].op;
      p[1] = insns_[i].flags;
      put32(p + 4, insns_[i].a);
      put32(p + 8, insns_[i].imm);
      put32(p + 12, insns_[i].imm2);
    }
    for (size_t i = 0; i < opts_.size(); ++i) {
      uint8_t* p = out.data() + optOff + i * 16;
      put32(p, opts_[i].text);
      put32(p + 4, opts_[i].cond);
      p[8] = opts_[i].flags;
      put32(p + 12, opts_[i].target);
    }
    if (!exprs_.empty()) {
      std::memcpy(out.data() + exprOff, exprs_.data(), exprs_.size());
    }
    for (size_t i = 0; i < strOffsets.size(); ++i) {
      put32(out.data() + strOff + i * 4, strOffsets[i]);
    }
    if (!strData.empty()) {
      std::memcpy(out.data() + strDataOff, strData.data(), strData.size());
    }
    for (size_t i = 0; i < scenes_.size(); ++i) {
      uint8_t* p = out.data() + sceneOff + i * 16;
      put32(p, scenes_[i].name);
      put32(p + 4, scenes_[i].entry);
    }
    for (size_t i = 0; i < vars_.size(); ++i) {
      uint8_t* p = out.data() + varOff + i * 12;
      put32(p, vars_[i]);
    }
    for (size_t i = 0; i < order_.size(); ++i) {
      put32(out.data() + orderOff + i * 4, order_[i]);
    }
    if (!images_.empty()) {
      put32(out.data() + imgHdrOff, uint32_t(images_.size()));
      uint32_t dataCursor = imgHdrOff + 4 + uint32_t(images_.size()) * 20;
      for (size_t i = 0; i < images_.size(); ++i) {
        uint8_t* p = out.data() + imgHdrOff + 4 + i * 20;
        put32(p, images_[i].name);
        put16(p + 4, images_[i].w);
        put16(p + 6, images_[i].h);
        p[8] = images_[i].format;
        p[9] = images_[i].align;
        put32(p + 12, dataCursor);
        put32(p + 16, uint32_t(images_[i].data.size()));
        if (!images_[i].data.empty()) {
          std::memcpy(out.data() + dataCursor, images_[i].data.data(), images_[i].data.size());
          dataCursor += uint32_t(images_[i].data.size());
        }
      }
    }
    return out;
  }

 private:
  static void put16(uint8_t* p, uint16_t v) {
    p[0] = uint8_t(v & 0xFF);
    p[1] = uint8_t((v >> 8) & 0xFF);
  }
  static void put32(uint8_t* p, uint32_t v) {
    p[0] = uint8_t(v & 0xFF);
    p[1] = uint8_t((v >> 8) & 0xFF);
    p[2] = uint8_t((v >> 16) & 0xFF);
    p[3] = uint8_t((v >> 24) & 0xFF);
  }
  static void pushU32(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(uint8_t(v & 0xFF));
    buf.push_back(uint8_t((v >> 8) & 0xFF));
    buf.push_back(uint8_t((v >> 16) & 0xFF));
    buf.push_back(uint8_t((v >> 24) & 0xFF));
  }

  std::vector<std::string> strs_;
  std::vector<uint32_t> vars_;
  std::vector<uint8_t> exprs_;
  std::vector<InsnSpec> insns_;
  std::vector<OptSpec> opts_;
  std::vector<SceneSpec> scenes_;
  std::vector<uint32_t> order_;
  std::vector<ImageSpec> images_;
};

void testGosubAndReturn() {
  PackBuilder b;
  const uint32_t sBefore = b.addStr("before");
  const uint32_t sSub = b.addStr("in-sub");
  const uint32_t sAfter = b.addStr("after");

  // pc 0: SAY "before"
  // pc 1: GOSUB -> 4
  // pc 2: SAY "after"
  // pc 3: ABORT
  // pc 4: SAY "in-sub"
  // pc 5: RETURN
  b.addInsn(vnp2::kSay, sBefore, 0, 0);
  b.addInsn(vnp2::kGosub, 0, 4, 0);
  b.addInsn(vnp2::kSay, sAfter, 0, 0);
  b.addInsn(vnp2::kAbort);
  b.addInsn(vnp2::kSay, sSub, 0, 0);
  b.addInsn(vnp2::kReturn);
  b.addScene("startup", 0);

  MemSource src(b.build());
  vnp2::Pack2 pack;
  std::string err;
  assert(pack.open(src, &err));

  std::vector<std::string> said;
  vnp2::Callbacks cb;
  cb.onSay = [&](const std::string& t) {
    said.push_back(t);
    return true;
  };
  vnp2::Vm vm(pack, cb);
  bool finished = false;
  assert(vm.run("startup", 100, &finished, &err));
  assert(finished);
  assert((said == std::vector<std::string>{"before", "in-sub", "after"}));
  std::printf("PASS: testGosubAndReturn\n");
}

void testGosubSceneAndReturn() {
  PackBuilder b;
  const uint32_t sBefore = b.addStr("before-scene");
  const uint32_t sSub = b.addStr("in-other-scene");
  const uint32_t sAfter = b.addStr("after-scene");

  // pc 0: SAY "before-scene"
  // pc 1: GOSUB_SCENE -> scene 1 (entry pc 4)
  // pc 2: SAY "after-scene"
  // pc 3: ABORT
  // pc 4: SAY "in-other-scene"
  // pc 5: RETURN (back to startup pc 2)
  b.addInsn(vnp2::kSay, sBefore);
  b.addInsn(vnp2::kGosubScene, 1, vnp2::kNoStr);
  b.addInsn(vnp2::kSay, sAfter);
  b.addInsn(vnp2::kAbort);
  b.addInsn(vnp2::kSay, sSub);
  b.addInsn(vnp2::kReturn);
  b.addScene("startup", 0);
  b.addScene("other", 4, false);

  MemSource src(b.build());
  vnp2::Pack2 pack;
  std::string err;
  assert(pack.open(src, &err));

  std::vector<std::string> said;
  vnp2::Callbacks cb;
  cb.onSay = [&](const std::string& t) {
    said.push_back(t);
    return true;
  };
  vnp2::Vm vm(pack, cb);
  bool finished = false;
  assert(vm.run("startup", 100, &finished, &err));
  assert(finished);
  assert((said == std::vector<std::string>{"before-scene", "in-other-scene", "after-scene"}));
  assert(vm.currentSceneName() == "startup");
  std::printf("PASS: testGosubSceneAndReturn\n");
}

void testSilentStartupPriming() {
  PackBuilder b;
  const uint32_t vGold = b.addVar("gold");
  const uint32_t eFortyTwo = b.addExprNum(42);
  const uint32_t eGold = b.addExprVar(vGold);
  const uint32_t sStartupMsg = b.addStr("startup-hidden");

  // startup (pc 0..2): SET gold=42, SAY "startup-hidden", END
  b.addInsn(vnp2::kSet, vGold, eFortyTwo, 0);
  b.addInsn(vnp2::kSay, sStartupMsg, 0, 0);
  b.addInsn(vnp2::kEnd);
  // ch1 (pc 3..5): IF gold -> skip to 5, SAY "gold-nonzero", ABORT
  b.addInsn(vnp2::kIf, 0, eGold, 5);
  b.addInsn(vnp2::kSay, b.addStr("gold-nonzero"), 0, 0);
  b.addInsn(vnp2::kAbort);

  b.addScene("startup", 0, false);
  b.addScene("ch1", 3, true);

  MemSource src(b.build());
  vnp2::Pack2 pack;
  std::string err;
  assert(pack.open(src, &err));

  std::vector<std::string> said;
  vnp2::Callbacks cb;
  cb.onSay = [&](const std::string& t) {
    said.push_back(t);
    return true;
  };
  vnp2::Vm vm(pack, cb);
  bool finished = false;
  assert(vm.run("ch1", 100, &finished, &err));
  assert(finished);
  assert((said == std::vector<std::string>{"gold-nonzero"}));
  std::printf("PASS: testSilentStartupPriming\n");
}

void testChoiceSaveResume() {
  PackBuilder b;
  const uint32_t sPrompt = b.addStr("Choose a path:");
  const uint32_t sOpt0 = b.addStr("Disabled path");
  const uint32_t sOpt1 = b.addStr("Open path");
  const uint32_t sRes0 = b.addStr("Picked disabled");
  const uint32_t sRes1 = b.addStr("Picked open");

  // pc 0: SAY "Choose a path:"
  // pc 1: CHOICE (opt 0..1)
  // pc 2: GOTO 0  (opt 0 loops back so disable_reuse can be tested across save/load)
  // pc 3: SAY "Picked open"
  // pc 4: ABORT
  b.addInsn(vnp2::kSay, sPrompt, 0, 0);
  b.addInsn(vnp2::kChoice, 0, 0, 2);
  b.addInsn(vnp2::kGoto, 0, 0, 0);
  b.addInsn(vnp2::kSay, sRes1, 0, 0);
  b.addInsn(vnp2::kAbort);
  (void)sRes0;

  b.addOpt(sOpt0, 2, vnp2::kDisableReuse);
  b.addOpt(sOpt1, 3, 0);
  b.addScene("startup", 0);

  MemSource src(b.build());
  vnp2::Pack2 pack;
  std::string err;
  assert(pack.open(src, &err));

  vnp2::Vm vm1(pack, vnp2::Callbacks{});
  vm1.setInteractive(true);
  assert(vm1.beginGame("startup", &err));
  bool finished = false;
  assert(vm1.advance(100, &finished, &err));
  assert(!finished);
  assert(vm1.screenText() == "Choose a path:");
  assert(vm1.hasChoices());
  assert((vm1.choices() == std::vector<std::string>{"Disabled path", "Open path"}));
  assert((vm1.choicesSelectable() == std::vector<bool>{true, true}));

  // Pick disable_reuse option 0, loop back to the same choice screen, then save.
  assert(vm1.pickOption(0, &err));
  assert(vm1.advance(100, &finished, &err));
  assert(!finished);
  assert(vm1.hasChoices());
  assert((vm1.choicesSelectable() == std::vector<bool>{false, true}));

  const std::string blob = vm1.saveState();

  vnp2::Vm vm2(pack, vnp2::Callbacks{});
  vm2.setInteractive(true);
  assert(vnp2::Vm::saveMatchesPack(blob, pack, &err));
  assert(vm2.loadState(blob, &err));
  assert(vm2.hasPendingScreen());
  assert(vm2.screenText() == "Choose a path:");
  assert(vm2.hasChoices());
  assert((vm2.choices() == std::vector<std::string>{"Disabled path", "Open path"}));
  assert((vm2.choicesSelectable() == std::vector<bool>{false, true}));

  assert(vm2.pickOption(1, &err));
  assert(vm2.advance(100, &finished, &err));
  assert(finished);
  assert(vm2.screenText() == "Picked open");
  std::printf("PASS: testChoiceSaveResume\n");
}

void testStatChartEntries() {
  PackBuilder b;
  const uint32_t vQiPct = b.addVar("qi_pct");
  const uint32_t vRoot = b.addVar("spirit_root");
  const uint32_t vStones = b.addVar("spirit_stones");
  const uint32_t vMorality = b.addVar("morality");

  const uint32_t e83 = b.addExprNum(83);
  const uint32_t eRoot = b.addExprStr("Wood, purity 67");
  const uint32_t e616 = b.addExprNum(616);
  const uint32_t e120 = b.addExprNum(120);

  const uint32_t sChart = b.addStr(
      "percent qi_pct Qi\n"
      "text spirit_root Spiritual root\n"
      "text spirit_stones\n"
      "opposed_pair morality\n"
      "Altruistic\n"
      "Selfish\n");

  b.addInsn(vnp2::kSet, vQiPct, e83);
  b.addInsn(vnp2::kSet, vRoot, eRoot);
  b.addInsn(vnp2::kSet, vStones, e616);
  b.addInsn(vnp2::kSet, vMorality, e120);
  b.addInsn(vnp2::kStatChart, 0, sChart);
  b.addInsn(vnp2::kPageBreak);
  b.addInsn(vnp2::kAbort);
  b.addScene("startup", 0);

  MemSource src(b.build());
  vnp2::Pack2 pack;
  std::string err;
  assert(pack.open(src, &err));

  vnp2::Vm vm(pack, vnp2::Callbacks{});
  vm.setInteractive(true);
  assert(vm.beginGame("startup", &err));
  bool finished = false;
  assert(vm.advance(100, &finished, &err));
  assert(!finished);
  assert(vm.hasChart());

  const auto& c = vm.chart();
  assert(c.size() == 4);
  assert(c[0].kind == vnp2::Vm::ChartEntry::kPercent);
  assert(c[0].label == "Qi");
  assert(c[0].value == 83.0);

  assert(c[1].kind == vnp2::Vm::ChartEntry::kText);
  assert(c[1].label == "Spiritual root");
  assert(c[1].textValue == "Wood, purity 67");

  assert(c[2].kind == vnp2::Vm::ChartEntry::kText);
  assert(c[2].label == "Spirit Stones");
  assert(c[2].textValue == "616");

  assert(c[3].kind == vnp2::Vm::ChartEntry::kOpposed);
  assert(c[3].opposed);
  assert(c[3].left == "Altruistic");
  assert(c[3].right == "Selfish");
  assert(c[3].value == 100.0);  // clamped 120 -> 100
  std::printf("PASS: testStatChartEntries\n");
}

void testStreamingSaveAndLoad() {
  PackBuilder b;
  const uint32_t vCount = b.addVar("count");
  const uint32_t vTitle = b.addVar("title");
  // Build enough vars (> 100) so the save stream tests delta skipping + multi-chunk reads.
  std::vector<uint32_t> extras;
  for (int i = 0; i < 120; ++i) extras.push_back(b.addVar("extra_" + std::to_string(i)));

  const uint32_t eSeven = b.addExprNum(7);
  const uint32_t eHero = b.addExprStr("Liu Xingrui");
  const uint32_t sPrompt = b.addStr("Ready to begin?");
  const uint32_t sOpt0 = b.addStr("Yes");
  const uint32_t sRes0 = b.addStr("Onward");

  b.addInsn(vnp2::kSet, vCount, eSeven);
  b.addInsn(vnp2::kSet, vTitle, eHero);
  // Set 80 extra vars non-zero so the delta save still spans multiple 512B chunks (> 1024B).
  for (int i = 0; i < 80; ++i) {
    b.addInsn(vnp2::kSet, extras[size_t(i)], eHero);
  }
  b.addInsn(vnp2::kSay, sPrompt);
  b.addInsn(vnp2::kChoice, 0, 0, 1);
  b.addInsn(vnp2::kSay, sRes0);
  b.addInsn(vnp2::kAbort);
  b.addOpt(sOpt0, uint32_t(80 + 4));
  b.addScene("startup", 0);

  MemSource src(b.build());
  vnp2::Pack2 pack;
  std::string err;
  assert(pack.open(src, &err));

  vnp2::Vm vm1(pack, vnp2::Callbacks{});
  vm1.setInteractive(true);
  assert(vm1.beginGame("startup", &err));
  bool finished = false;
  assert(vm1.advance(400, &finished, &err));
  assert(!finished);
  assert(vm1.hasChoices());

  std::vector<uint8_t> saved;
  assert(vm1.saveStateTo([&](const void* p, size_t n) {
    const auto* bp = static_cast<const uint8_t*>(p);
    saved.insert(saved.end(), bp, bp + n);
    return true;
  }));
  assert(saved.size() > 1024);
  assert(vnp2::Vm::saveHeaderMatchesPack(saved.data(), 24, pack, &err));

  std::string metaScene;
  size_t moff = 0;
  assert(vnp2::Vm::readSaveMeta(
      [&](void* dst, size_t maxLen) -> size_t {
        if (moff >= saved.size()) return 0;
        const size_t n = std::min(maxLen, saved.size() - moff);
        std::memcpy(dst, saved.data() + moff, n);
        moff += n;
        return n;
      },
      pack, &metaScene, &err));
  assert(metaScene == "startup");

  vnp2::Vm vm2(pack, vnp2::Callbacks{});
  vm2.setInteractive(true);
  size_t off = 0;
  // Feed 7 bytes per read call to exercise BufReader refill boundaries.
  assert(vm2.loadStateFrom(
      [&](void* dst, size_t maxLen) -> size_t {
        if (off >= saved.size()) return 0;
        const size_t n = std::min<size_t>({7, maxLen, saved.size() - off});
        std::memcpy(dst, saved.data() + off, n);
        off += n;
        return n;
      },
      &err));
  assert(off == saved.size());
  assert(vm2.hasChoices());
  assert(vm2.screenText() == "Ready to begin?");
  assert(vm2.pickOption(0, &err));
  assert(vm2.advance(100, &finished, &err));
  assert(finished);
  assert(vm2.screenText() == "Onward");
  std::printf("PASS: testStreamingSaveAndLoad (saved=%zu bytes, sizeof(Value)=%zu)\n",
              saved.size(), sizeof(vnp2::Value));
}

void testStatsOverlayCombinedAndDeltaSave() {
  PackBuilder b;
  const uint32_t vGold = b.addVar("gold");
  for (int i = 0; i < 60; ++i) b.addVar("unused_" + std::to_string(i));
  const uint32_t eGoldVal = b.addExprNum(55);
  const uint32_t sIntro = b.addStr("You stand before the gate.");
  const uint32_t sOptMain = b.addStr("Enter gate");
  const uint32_t sAfterMain = b.addStr("Inside the courtyard.");

  const uint32_t sStatHdr = b.addStr("Hero Status");
  const uint32_t sChart = b.addStr("percent gold Gold\n");
  const uint32_t sOptClose = b.addStr("Return to story");

  // startup (pc 0..5)
  b.addInsn(vnp2::kSet, vGold, eGoldVal);
  b.addInsn(vnp2::kSay, sIntro);
  b.addInsn(vnp2::kChoice, 0, 0, 1);  // opt 0 -> target 4
  b.addInsn(vnp2::kAbort);
  b.addInsn(vnp2::kSay, sAfterMain);
  b.addInsn(vnp2::kAbort);
  b.addOpt(sOptMain, 4);

  // choicescript_stats (pc 6..10): text + linebreak + stat_chart + choice -> finish
  b.addInsn(vnp2::kSay, sStatHdr);
  b.addInsn(vnp2::kLineBreak);
  b.addInsn(vnp2::kStatChart, 0, sChart);
  b.addInsn(vnp2::kChoice, 0, 1, 1);  // opt 1 -> target 10
  b.addInsn(vnp2::kFinish);
  b.addOpt(sOptClose, 10);

  b.addScene("startup", 0);
  b.addScene("choicescript_stats", 6);

  MemSource src(b.build());
  vnp2::Pack2 pack;
  std::string err;
  assert(pack.open(src, &err));

  vnp2::Vm vm(pack, vnp2::Callbacks{});
  vm.setInteractive(true);
  assert(vm.hasStatsScene());
  assert(vm.beginGame("startup", &err));
  bool finished = false;
  assert(vm.advance(100, &finished, &err));
  assert(!finished && vm.hasChoices());
  assert(vm.currentSceneName() == "startup");

  // Verify delta save only stores 1 non-zero var out of 61 -> very compact!
  std::vector<uint8_t> deltaSaved;
  assert(vm.saveStateTo([&](const void* p, size_t n) {
    const auto* bp = static_cast<const uint8_t*>(p);
    deltaSaved.insert(deltaSaved.end(), bp, bp + n);
    return true;
  }));
  assert(deltaSaved.size() < 200);

  // Open stats overlay: combines narration + chart + choices in one screen.
  assert(vm.enterStats(&err));
  assert(vm.inStats());
  assert(vm.advance(100, &finished, &err));
  assert(!finished);
  assert(vm.screenText() == "Hero Status\n");
  assert(vm.hasChart() && vm.chart().size() == 1 && vm.chart()[0].value == 55.0);
  assert(vm.hasChoices() && vm.choices().size() == 1);

  // Picking option triggers *finish inside stats, which closes stats back to main story.
  assert(vm.pickOption(0, &err));
  assert(vm.advance(100, &finished, &err));
  assert(!finished);
  assert(!vm.inStats());
  assert(vm.currentSceneName() == "startup");
  assert(vm.hasChoices());
  assert(vm.screenText() == "You stand before the gate.");

  // Advance main story to completion.
  assert(vm.pickOption(0, &err));
  assert(vm.advance(100, &finished, &err));
  assert(finished);
  assert(vm.screenText() == "Inside the courtyard.");
  std::printf("PASS: testStatsOverlayCombinedAndDeltaSave (delta=%zuB)\n", deltaSaved.size());
}

void testV2InlineImageAndSnapshot() {
  PackBuilder b;
  const uint32_t vRank = b.addVar("rank");
  const uint32_t eRank = b.addExprNum(75);
  // Raw 16x4 image (2 bytes/row = 8 bytes total)
  std::vector<uint8_t> rawImg = {0xAA, 0x55, 0xFF, 0x00, 0x0F, 0xF0, 0x12, 0x34};
  const uint32_t imgRaw = b.addImage("banner.png", 16, 4, 0, 1, rawImg);
  // PackBits 16x4 image: 8 bytes repeated 0x3C -> PackBits control (257 - 8 = 249), byte 0x3C
  std::vector<uint8_t> rleImg = {249, 0x3C};
  const uint32_t imgRle = b.addImage("emblem.png", 16, 4, 1, 2, rleImg);

  const uint32_t sIntro = b.addStr("[b]Chapter I[/b]");
  const uint32_t sOpt = b.addStr("Continue");
  const uint32_t sDone = b.addStr("Next scene");
  const uint32_t sStatsTxt = b.addStr("Stats header");

  b.addInsn(vnp2::kSet, vRank, eRank);
  b.addInsn(vnp2::kImage, imgRaw, b.addStr("banner.png"), 1);
  b.addInsn(vnp2::kSay, sIntro);
  b.addInsn(vnp2::kChoice, 0, 0, 1);  // opt 0 -> pc 5
  b.addInsn(vnp2::kAbort);
  b.addInsn(vnp2::kImage, imgRle, b.addStr("emblem.png"), 2);
  b.addInsn(vnp2::kSay, sDone);
  b.addInsn(vnp2::kAbort);
  b.addOpt(sOpt, 5);

  b.addInsn(vnp2::kSay, sStatsTxt);
  b.addInsn(vnp2::kFinish);

  b.addScene("startup", 0);
  b.addScene("choicescript_stats", 8);

  MemSource src(b.build());
  vnp2::Pack2 pack;
  std::string err;
  assert(pack.open(src, &err));
  assert(pack.imageCount() == 2);

  // Verify row streaming for both raw and PackBits formats.
  std::vector<uint8_t> decodedRaw, decodedRle;
  assert(pack.decodeImageRows(
      0, [&](int, const uint8_t* row, uint16_t) { decodedRaw.insert(decodedRaw.end(), row, row + 2); },
      &err));
  assert(decodedRaw == rawImg);

  assert(pack.decodeImageRows(
      1, [&](int, const uint8_t* row, uint16_t) { decodedRle.insert(decodedRle.end(), row, row + 2); },
      &err));
  assert(decodedRle == std::vector<uint8_t>(8, 0x3C));

  vnp2::Vm vm(pack, vnp2::Callbacks{});
  vm.setInteractive(true);
  assert(vm.beginGame("startup", &err));
  bool finished = false;
  assert(vm.advance(100, &finished, &err));
  assert(!finished);
  assert(vm.hasImage() && vm.pendingImage() == 0 && vm.pendingImageAlign() == 1);
  assert(vm.screenText() == "[b]Chapter I[/b]");
  assert(vm.hasChoices());

  // Entering and exiting choicescript_stats preserves pending story image state.
  assert(vm.enterStats(&err));
  assert(!vm.hasImage());
  assert(vm.advance(100, &finished, &err));
  assert(vm.screenText() == "Stats header");
  assert(vm.exitStats());
  assert(vm.hasImage() && vm.pendingImage() == 0 && vm.pendingImageAlign() == 1);

  assert(vm.pickOption(0, &err));
  assert(!vm.hasImage());
  assert(vm.advance(100, &finished, &err));
  assert(finished);
  assert(vm.hasImage() && vm.pendingImage() == 1 && vm.pendingImageAlign() == 2);
  assert(vm.screenText() == "Next scene");
  std::printf("PASS: testV2InlineImageAndSnapshot\n");
}

}  // namespace

int main() {
  testGosubAndReturn();
  testGosubSceneAndReturn();
  testSilentStartupPriming();
  testChoiceSaveResume();
  testStatChartEntries();
  testStreamingSaveAndLoad();
  testStatsOverlayCombinedAndDeltaSave();
  testV2InlineImageAndSnapshot();
  return 0;
}
