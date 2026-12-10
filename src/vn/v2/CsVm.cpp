// CsVm.cpp - instruction dispatch. Semantics mirror cs-poma/csrun.py; that script
// is the reference, and the host tracer compares the two traces line by line.
#include "CsVm.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

namespace vnp2 {

Vm::Vm(Pack2& pack, Callbacks cb) : pack_(pack), cb_(std::move(cb)), store_(&vars_, this) {
  vars_.resize(pack_.varCount());
  for (auto& v : vars_) v = Value::Num(0);
}

int Vm::randBetween(int lo, int hi) {
  // LCG: deterministic on purpose so a host run can be compared with the device.
  // Sama persis dengan acuan Python (csrun.py) supaya jejak bisa dibandingkan.
  rng_ = (rng_ * 1103515245ull + 12345ull) & 0x7FFFFFFFull;
  if (hi < lo) std::swap(lo, hi);
  const uint64_t span = uint64_t(hi - lo) + 1;
  return int(lo + int64_t(rng_ % span));
}

namespace {
template <typename V>
auto findPair(std::vector<std::pair<std::string, V>>& vec, const std::string& key) {
  return std::lower_bound(vec.begin(), vec.end(), key,
                          [](const std::pair<std::string, V>& a, const std::string& k) {
                            return a.first < k;
                          });
}

template <typename V>
V& upsertPair(std::vector<std::pair<std::string, V>>& vec, std::string key, V val) {
  auto it = findPair(vec, key);
  if (it != vec.end() && it->first == key) {
    it->second = std::move(val);
    return it->second;
  }
  return vec.emplace(it, std::move(key), std::move(val))->second;
}
}  // namespace

// Resolves "base[index]" against the declared arrays. Unknown names return
// nullptr so the caller keeps its old error path.
Value* Vm::dynSlot(const std::string& name) {
  // ChoiceScript spells an array element as "<base>_<index>" ("flags_1"), which
  // is exactly what the expression compiler produces for "flags[1]".
  for (const auto& kv : arrays_) {
    const std::string& base = kv.first;
    if (name.size() <= base.size() + 1) continue;
    if (name.compare(0, base.size(), base) != 0) continue;
    if (name[base.size()] != '_') continue;
    auto it = findPair(arrVals_, name);
    if (it == arrVals_.end() || it->first != name) {
      it = arrVals_.emplace(it, name, kv.second.def);
    }
    return &it->second;
  }
  return nullptr;
}

bool Vm::eval(uint32_t off, Value* out, std::string* err) {
  return pack_.evalExpr(off, store_, out, err);
}

bool Vm::truth(uint32_t off, bool* out, std::string* err) {
  Value v;
  if (!eval(off, &v, err)) return false;
  return jsBool(v, out, err);
}

// *params a b c: bind the values pushed by *gosub_scene to the subroutine's
// parameter names. ChoiceScript treats these as locals; here they live in the
// same store as *temp, which is enough because calls do not recurse into
// themselves for more than one level in this corpus.
bool Vm::bindParams(uint32_t nameListStr, std::string* err) {
  std::string names;
  if (!pack_.strAt(nameListStr, &names)) { *err = "param list out of range"; return false; }
  const std::vector<Value>& supplied = callStack_.empty() ? pendingArgs_ : callStack_.back().args;
  size_t begin = 0, arg = 0;
  while (begin <= names.size()) {
    size_t end = names.find('\x1f', begin);
    if (end == std::string::npos) end = names.size();
    const std::string name = names.substr(begin, end - begin);
    if (!name.empty()) {
      const int64_t idx = pack_.varByName(name);
      if (idx >= 0 && uint32_t(idx) < vars_.size()) {
        vars_[uint32_t(idx)] = arg < supplied.size() ? supplied[arg] : Value{};
      }
    }
    ++arg;
    if (end == names.size()) break;
    begin = end + 1;
  }
  return true;
}

bool Vm::enterScene(uint32_t sceneIdx, uint32_t labelStr, std::string* err) {
  Scene sc;
  if (!pack_.sceneAt(sceneIdx, &sc)) { if (err) *err = "scene out of range"; return false; }
  uint32_t pc = sc.entry;
  if (labelStr != kNoStr) {
    std::string label;
    if (!pack_.strAt(labelStr, &label)) { if (err) *err = "label string out of range"; return false; }
    if (!label.empty()) {
      const int64_t at = pack_.labelPc(sceneIdx, label, err);
      if (at < 0) { if (err) *err = "label '" + label + "' not in scene"; return false; }
      pc = uint32_t(at);
    }
  }
  scene_ = sceneIdx;
  pc_ = pc;
  std::string name;
  pack_.strAt(sc.name, &name);
  if (!silent_ && cb_.onScene) cb_.onScene(name);
  return true;
}

bool Vm::advanceScene(bool* done, std::string* err) {
  // Falling off the end of a scene moves to the next one in the *scene_list order.
  uint32_t pos = 0xFFFFFFFFu;
  for (uint32_t i = 0; i < pack_.orderCount(); ++i) {
    uint32_t idx = 0;
    if (!pack_.orderAt(i, &idx)) { if (err) *err = "order table unreadable"; return false; }
    if (idx == scene_) { pos = i; break; }
  }
  if (pos != 0xFFFFFFFFu) {
    uint32_t next = 0;
    if (pos + 1 < pack_.orderCount() && pack_.orderAt(pos + 1, &next)) {
      return enterScene(next, kNoStr, err);
    }
    *done = true;
    return true;
  }
  // Helper scene such as startup: continue at the first playable scene.
  if (pack_.orderCount()) {
    uint32_t first = 0;
    if (pack_.orderAt(0, &first)) return enterScene(first, kNoStr, err);
  }
  *done = true;
  return true;
}

// Look up the start scene, prime startup.scene (*create, achievements) and enter
// the requested scene. Split out of run() so the reader can drive the VM itself.
bool Vm::beginGame(const std::string& sceneName, std::string* err) {
  uint32_t idx = 0xFFFFFFFFu;
  for (uint32_t i = 0; i < pack_.sceneCount(); ++i) {
    Scene sc;
    std::string name;
    if (!pack_.sceneAt(i, &sc) || !pack_.strAt(sc.name, &name)) { *err = "scene table unreadable"; return false; }
    if (name == sceneName) { idx = i; break; }
  }
  if (idx == 0xFFFFFFFFu) { *err = "scene '" + sceneName + "' not found"; return false; }

  // The real engine runs startup.scene first (that is where *create lives), then
  // enters the first playable scene. Skipping it leaves every variable at 0 and
  // every *if fails, so do it here whenever the caller asked for a later scene.
  if (sceneName != "startup") {
    uint32_t startupIdx = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < pack_.sceneCount(); ++i) {
      Scene sc;
      std::string name;
      if (!pack_.sceneAt(i, &sc) || !pack_.strAt(sc.name, &name)) { *err = "scene table unreadable"; return false; }
      if (name == "startup") { startupIdx = i; break; }
    }
    if (startupIdx != 0xFFFFFFFFu) {
      scene_ = startupIdx;
      Scene sc;
      if (!pack_.sceneAt(startupIdx, &sc)) { *err = "scene table unreadable"; return false; }
      pc_ = sc.entry;
      std::string savedErr;
      silent_ = true;
      for (uint32_t guard = 0; guard < 5000; ++guard) {
        Insn in;
        if (!pack_.insnAt(pc_, &in)) break;
        if (in.op == kEnd) break;
        bool done = false;
        if (!step(&done, &savedErr)) { silent_ = false; *err = savedErr; return false; }
        if (done) break;
      }
      silent_ = false;
    }
  }

  screen_.clear();
  choicesReady_ = false;
  chart_.clear();
  chartReady_ = false;
  imageIdx_ = -1;
  imageAlign_ = 0;
  yielded_ = false;
  statsActive_ = false;
  savedStory_.reset();
  return enterScene(idx, kNoStr, err);
}

std::string Vm::currentSceneName() const {
  Scene sc;
  std::string nm;
  if (pack_.sceneAt(scene_, &sc) && pack_.strAt(sc.name, &nm)) return nm;
  return "";
}

bool Vm::hasStatsScene() const {
  for (uint32_t i = 0; i < pack_.sceneCount(); ++i) {
    Scene sc;
    std::string nm;
    if (pack_.sceneAt(i, &sc) && pack_.strAt(sc.name, &nm) && nm == "choicescript_stats") {
      return true;
    }
  }
  return false;
}

bool Vm::enterStats(std::string* err) {
  if (statsActive_) return true;
  uint32_t statsIdx = 0xFFFFFFFFu;
  for (uint32_t i = 0; i < pack_.sceneCount(); ++i) {
    Scene sc;
    std::string nm;
    if (pack_.sceneAt(i, &sc) && pack_.strAt(sc.name, &nm) && nm == "choicescript_stats") {
      statsIdx = i;
      break;
    }
  }
  if (statsIdx == 0xFFFFFFFFu) {
    if (err) *err = "choicescript_stats scene not found";
    return false;
  }
  auto snap = std::make_unique<StorySnapshot>();
  snap->scene = scene_;
  snap->pc = pc_;
  snap->choicePc = choicePc_;
  snap->screen = std::move(screen_);
  snap->shown = std::move(shown_);
  snap->sel = std::move(sel_);
  snap->optIdx = std::move(optIdx_);
  snap->target = std::move(target_);
  snap->choicesReady = choicesReady_;
  snap->chartReady = chartReady_;
  snap->chart = std::move(chart_);
  snap->imageIdx = imageIdx_;
  snap->imageAlign = imageAlign_;
  snap->callStack = std::move(callStack_);
  snap->pendingArgs = std::move(pendingArgs_);

  savedStory_ = std::move(snap);
  statsActive_ = true;
  clearScreenText();
  shown_.clear();
  sel_.clear();
  optIdx_.clear();
  target_.clear();
  callStack_.clear();
  pendingArgs_.clear();
  yielded_ = false;
  if (!enterScene(statsIdx, kNoStr, err)) {
    exitStats();
    return false;
  }
  return true;
}

bool Vm::exitStats() {
  if (!statsActive_ || !savedStory_) return false;
  scene_ = savedStory_->scene;
  pc_ = savedStory_->pc;
  choicePc_ = savedStory_->choicePc;
  screen_ = std::move(savedStory_->screen);
  shown_ = std::move(savedStory_->shown);
  sel_ = std::move(savedStory_->sel);
  optIdx_ = std::move(savedStory_->optIdx);
  target_ = std::move(savedStory_->target);
  choicesReady_ = savedStory_->choicesReady;
  chartReady_ = savedStory_->chartReady;
  chart_ = std::move(savedStory_->chart);
  imageIdx_ = savedStory_->imageIdx;
  imageAlign_ = savedStory_->imageAlign;
  callStack_ = std::move(savedStory_->callStack);
  pendingArgs_ = std::move(savedStory_->pendingArgs);
  savedStory_.reset();
  statsActive_ = false;
  yielded_ = false;
  return true;
}

// Runs until a screen is ready (text or choices), the story ends, or the step
// budget runs out. `finished` is only set when the story really ended.
bool Vm::advance(uint32_t maxSteps, bool* finished, std::string* err) {
  *finished = false;
  yielded_ = false;
  for (uint32_t i = 0; i < maxSteps; ++i) {
    bool done = false;
    if (!step(&done, err)) return false;
    if (done) { *finished = true; return true; }
    if (yielded_) { yielded_ = false; return true; }
  }
  return true;
}

// Applies the choice the player picked from the pending screen.
bool Vm::pickOption(uint32_t visibleIndex, std::string* err) {
  if (!choicesReady_ || visibleIndex >= target_.size()) { *err = "no pending choice"; return false; }
  if (visibleIndex < optIdx_.size()) used_.emplace_back(choicePc_, optIdx_[visibleIndex]);
  pc_ = target_[visibleIndex];
  choicesReady_ = false;
  screen_.clear();
  shown_.clear();
  sel_.clear();
  chart_.clear();
  chartReady_ = false;
  imageIdx_ = -1;
  imageAlign_ = 0;
  return true;
}

// ---- save / restore -------------------------------------------------------
// Little binary stream: magic, version, position, variables, call stack, reuse
// table. Streamed through a 512-byte stack buffer so saving/loading 1,755+
// variables never allocates a whole-file std::string on ESP32-C3.
namespace {
constexpr char kSaveMagic[4] = {'V', 'N', '2', 'S'};
constexpr uint32_t kSaveVersion = 5;  // delta vars + scene name metadata
constexpr size_t kSaveHeaderBytes = 20;
constexpr uint32_t kMaxSaveStrLen = 65536;

struct BufWriter {
  uint8_t buf[512];
  size_t used = 0;
  const Vm::SaveWriteFn& fn;

  bool write(const void* data, size_t len) {
    const auto* p = static_cast<const uint8_t*>(data);
    while (len > 0) {
      if (used == sizeof(buf) && !flush()) return false;
      const size_t chunk = std::min(len, sizeof(buf) - used);
      std::memcpy(buf + used, p, chunk);
      used += chunk;
      p += chunk;
      len -= chunk;
    }
    return true;
  }
  bool flush() {
    if (used == 0) return true;
    const bool ok = fn(buf, used);
    used = 0;
    return ok;
  }
  template <typename T>
  bool putScalar(T v) {
    return write(&v, sizeof(T));
  }
  bool writeStr(const char* s, uint32_t len) {
    return putScalar(len) && (len == 0 || write(s, len));
  }
  bool writeValue(const Value& v) {
    if (!putScalar(uint8_t(v.kind))) return false;
    if (v.kind == Value::kStr) return writeStr(v.cStr(), v.strLen());
    return putScalar(v.num) && putScalar(uint8_t(v.boolean ? 1 : 0));
  }
};

struct BufReader {
  uint8_t buf[512];
  size_t pos = 0;
  size_t avail = 0;
  const Vm::SaveReadFn& fn;

  bool read(void* dst, size_t len) {
    auto* p = static_cast<uint8_t*>(dst);
    while (len > 0) {
      if (pos == avail) {
        avail = fn(buf, sizeof(buf));
        pos = 0;
        if (avail == 0) return false;
      }
      const size_t chunk = std::min(len, avail - pos);
      std::memcpy(p, buf + pos, chunk);
      pos += chunk;
      p += chunk;
      len -= chunk;
    }
    return true;
  }
  template <typename T>
  bool takeScalar(T* v) {
    return read(v, sizeof(T));
  }
  bool readStr(std::string* out) {
    uint32_t n = 0;
    if (!takeScalar(&n) || n > kMaxSaveStrLen) return false;
    out->resize(n);
    return n == 0 || read(&(*out)[0], n);
  }
  bool readValue(Value* v) {
    uint8_t kind = 0;
    if (!takeScalar(&kind) || kind > Value::kBool) return false;
    if (kind == Value::kStr) {
      uint32_t n = 0;
      if (!takeScalar(&n) || n > kMaxSaveStrLen) return false;
      if (n == 0) {
        *v = Value::Str("", 0);
        return true;
      }
      std::string tmp(n, '\0');
      if (!read(&tmp[0], n)) return false;
      *v = Value::Str(tmp);
      return true;
    }
    double num = 0;
    uint8_t b = 0;
    if (!takeScalar(&num) || !takeScalar(&b)) return false;
    *v = (kind == Value::kBool) ? Value::Bool(b != 0) : Value::Num(num);
    return true;
  }
};
}  // namespace

bool Vm::saveStateTo(const SaveWriteFn& writeFn) const {
  if (!writeFn) return false;
  BufWriter w{{}, 0, writeFn};
  if (!w.write(kSaveMagic, sizeof(kSaveMagic))) return false;
  if (!w.putScalar(kSaveVersion)) return false;
  // Fingerprint: a recompiled pack shifts every pc, so a save from the previous
  // build must be rejected rather than resuming in the wrong place.
  if (!w.putScalar(pack_.insnCount()) || !w.putScalar(pack_.varCount()) ||
      !w.putScalar(pack_.stringCount())) {
    return false;
  }
  const std::string scName = currentSceneName();
  if (!w.writeStr(scName.data(), uint32_t(std::min<size_t>(scName.size(), 64)))) return false;
  if (!w.putScalar(scene_)) return false;
  // Saved on a choice screen: store the choice instruction itself, so resuming
  // re-presents the options instead of falling through past them.
  if (!w.putScalar(choicesReady_ ? choicePc_ : pc_)) return false;
  if (!w.putScalar(rng_) || !w.putScalar(unsupported_)) return false;
  // The page on screen travels with the save: otherwise resuming mid-page would
  // silently skip the paragraph the player was reading. Bit 1 records whether
  // a choice menu was open at choicePc_.
  const uint8_t screenFlags = uint8_t((screen_.empty() ? 0 : 1) | (choicesReady_ ? 2 : 0));
  if (!w.putScalar(screenFlags) || !w.writeStr(screen_.data(), uint32_t(screen_.size()))) {
    return false;
  }
  uint32_t nonDefault = 0;
  for (const Value& v : vars_) {
    if (!(v.kind == Value::kNum && v.num == 0.0)) ++nonDefault;
  }
  if (!w.putScalar(nonDefault)) return false;
  for (uint32_t i = 0; i < vars_.size(); ++i) {
    const Value& v = vars_[i];
    if (v.kind == Value::kNum && v.num == 0.0) continue;
    if (!w.putScalar(i) || !w.writeValue(v)) return false;
  }
  // *temp_array declarations and the slots already touched.
  if (!w.putScalar(uint32_t(arrays_.size()))) return false;
  for (const auto& kv : arrays_) {
    if (!w.writeStr(kv.first.data(), uint32_t(kv.first.size())) ||
        !w.putScalar(kv.second.count) || !w.writeValue(kv.second.def)) {
      return false;
    }
  }
  if (!w.putScalar(uint32_t(arrVals_.size()))) return false;
  for (const auto& kv : arrVals_) {
    if (!w.writeStr(kv.first.data(), uint32_t(kv.first.size())) || !w.writeValue(kv.second)) {
      return false;
    }
  }
  if (!w.putScalar(uint32_t(callStack_.size()))) return false;
  for (const Frame& f : callStack_) {
    if (!w.putScalar(f.scene) || !w.putScalar(f.pc) || !w.putScalar(uint32_t(f.args.size()))) {
      return false;
    }
    for (const Value& v : f.args) {
      if (!w.writeValue(v)) return false;
    }
  }
  if (!w.putScalar(uint32_t(used_.size()))) return false;
  for (const auto& u : used_) {
    if (!w.putScalar(u.first) || !w.putScalar(u.second)) return false;
  }
  return w.flush();
}

std::string Vm::saveState() const {
  std::string out;
  saveStateTo([&out](const void* data, size_t len) {
    out.append(static_cast<const char*>(data), len);
    return true;
  });
  return out;
}

bool Vm::saveHeaderMatchesPack(const uint8_t* hdr, size_t len, const Pack2& pack, std::string* err) {
  if (!hdr || len < sizeof(kSaveMagic) || std::memcmp(hdr, kSaveMagic, sizeof(kSaveMagic)) != 0) {
    if (err) *err = "not a save file";
    return false;
  }
  if (len < 8) {
    if (err) *err = "truncated save";
    return false;
  }
  uint32_t version = 0;
  std::memcpy(&version, hdr + 4, sizeof(version));
  if (version != kSaveVersion) {
    if (err) *err = "save version";
    return false;
  }
  if (len < kSaveHeaderBytes) {
    if (err) *err = "truncated save";
    return false;
  }
  uint32_t fpInsn = 0, fpVar = 0, fpStr = 0;
  std::memcpy(&fpInsn, hdr + 8, sizeof(fpInsn));
  std::memcpy(&fpVar, hdr + 12, sizeof(fpVar));
  std::memcpy(&fpStr, hdr + 16, sizeof(fpStr));
  if (fpInsn != pack.insnCount() || fpVar != pack.varCount() || fpStr != pack.stringCount()) {
    if (err) *err = "this save belongs to another build of the story";
    return false;
  }
  return true;
}

bool Vm::saveMatchesPack(const std::string& blob, const Pack2& pack, std::string* err) {
  return saveHeaderMatchesPack(reinterpret_cast<const uint8_t*>(blob.data()), blob.size(), pack, err);
}

bool Vm::readSaveMeta(const SaveReadFn& readFn, const Pack2& pack,
                      std::string* sceneNameOut, std::string* err) {
  if (!readFn) {
    if (err) *err = "no save reader";
    return false;
  }
  BufReader r{{}, 0, 0, readFn};
  uint8_t hdr[kSaveHeaderBytes];
  if (!r.read(hdr, sizeof(hdr))) {
    if (err) *err = "truncated save";
    return false;
  }
  if (!saveHeaderMatchesPack(hdr, sizeof(hdr), pack, err)) return false;
  std::string scName;
  if (!r.readStr(&scName)) {
    if (err) *err = "truncated save";
    return false;
  }
  if (sceneNameOut) *sceneNameOut = std::move(scName);
  return true;
}

bool Vm::loadStateFrom(const SaveReadFn& readFn, std::string* err) {
  if (!readFn) {
    if (err) *err = "no save reader";
    return false;
  }
  BufReader r{{}, 0, 0, readFn};
  uint8_t hdr[kSaveHeaderBytes];
  if (!r.read(hdr, sizeof(hdr))) {
    if (err) *err = "truncated save";
    return false;
  }
  if (!saveHeaderMatchesPack(hdr, sizeof(hdr), pack_, err)) return false;

  std::string savedSceneName;
  if (!r.readStr(&savedSceneName) || !r.takeScalar(&scene_) || !r.takeScalar(&pc_) ||
      !r.takeScalar(&rng_) || !r.takeScalar(&unsupported_)) {
    if (err) *err = "truncated save";
    return false;
  }
  uint8_t screenFlags = 0;
  if (!r.takeScalar(&screenFlags) || !r.readStr(&screen_)) {
    if (err) *err = "truncated screen";
    return false;
  }
  uint32_t nonDefault = 0;
  if (!r.takeScalar(&nonDefault) || nonDefault > vars_.size()) {
    if (err) *err = "truncated variables";
    return false;
  }
  for (Value& v : vars_) v = Value::Num(0);
  for (uint32_t i = 0; i < nonDefault; ++i) {
    uint32_t idx = 0;
    Value v;
    if (!r.takeScalar(&idx) || idx >= vars_.size() || !r.readValue(&v)) {
      if (err) *err = "truncated variables";
      return false;
    }
    vars_[idx] = std::move(v);
  }
  uint32_t nArrays = 0;
  if (!r.takeScalar(&nArrays)) {
    if (err) *err = "truncated arrays";
    return false;
  }
  arrays_.clear();
  for (uint32_t i = 0; i < nArrays; ++i) {
    std::string name;
    ArrayDef def;
    if (!r.readStr(&name) || !r.takeScalar(&def.count) || !r.readValue(&def.def)) {
      if (err) *err = "truncated arrays";
      return false;
    }
    upsertPair(arrays_, std::move(name), std::move(def));
  }
  uint32_t nSlots = 0;
  if (!r.takeScalar(&nSlots)) {
    if (err) *err = "truncated arrays";
    return false;
  }
  arrVals_.clear();
  for (uint32_t i = 0; i < nSlots; ++i) {
    std::string name;
    Value v;
    if (!r.readStr(&name) || !r.readValue(&v)) {
      if (err) *err = "truncated arrays";
      return false;
    }
    upsertPair(arrVals_, std::move(name), std::move(v));
  }
  uint32_t frames = 0;
  if (!r.takeScalar(&frames)) {
    if (err) *err = "truncated stack";
    return false;
  }
  callStack_.clear();
  for (uint32_t i = 0; i < frames; ++i) {
    Frame f;
    uint32_t n = 0;
    if (!r.takeScalar(&f.scene) || !r.takeScalar(&f.pc) || !r.takeScalar(&n)) {
      if (err) *err = "truncated stack";
      return false;
    }
    for (uint32_t j = 0; j < n; ++j) {
      Value v;
      if (!r.readValue(&v)) {
        if (err) *err = "truncated args";
        return false;
      }
      f.args.push_back(std::move(v));
    }
    callStack_.push_back(std::move(f));
  }
  uint32_t used = 0;
  if (!r.takeScalar(&used)) {
    if (err) *err = "truncated reuse table";
    return false;
  }
  used_.clear();
  for (uint32_t i = 0; i < used; ++i) {
    uint32_t a = 0, b = 0;
    if (!r.takeScalar(&a) || !r.takeScalar(&b)) {
      if (err) *err = "truncated reuse table";
      return false;
    }
    used_.emplace_back(a, b);
  }
  // The pending page stays, but choice state is rebuilt by re-running the choice
  // instruction, so drop it here.
  pendingArgs_.clear();
  shown_.clear();
  sel_.clear();
  optIdx_.clear();
  target_.clear();
  choicesReady_ = false;
  chart_.clear();
  chartReady_ = false;
  imageIdx_ = -1;
  imageAlign_ = 0;
  statsActive_ = false;
  savedStory_.reset();
  yielded_ = false;
  if ((screenFlags & 2u) != 0 && interactive_) {
    bool done = false;
    if (!step(&done, err)) return false;
    yielded_ = false;
  }
  return true;
}

bool Vm::loadState(const std::string& blob, std::string* err) {
  size_t at = 0;
  return loadStateFrom(
      [&blob, &at](void* dst, size_t maxLen) -> size_t {
        if (at >= blob.size()) return 0;
        const size_t n = std::min(maxLen, blob.size() - at);
        std::memcpy(dst, blob.data() + at, n);
        at += n;
        return n;
      },
      err);
}

// Writes what the player typed (or picked) back into the story and lets the
// machine continue from the instruction after the input.
bool Vm::submitInput(const std::string& text, std::string* err) {
  if (!inputReady_) { *err = "no input pending"; return false; }
  if (input_.varIndex >= vars_.size()) { *err = "input target out of range"; return false; }
  if (input_.numeric) {
    const double raw = std::atof(text.c_str());
    double v = std::round(raw);
    if (v < input_.min) v = input_.min;
    if (v > input_.max) v = input_.max;
    vars_[input_.varIndex] = Value::Num(v);
  } else {
    vars_[input_.varIndex] = Value::Str(text);
  }
  inputReady_ = false;
  input_ = InputRequest{};
  return true;
}

void Vm::cancelInput() {
  inputReady_ = false;
  input_ = InputRequest{};
}

bool Vm::run(const std::string& sceneName, uint32_t maxSteps, bool* finished, std::string* err) {
  *finished = false;
  if (!beginGame(sceneName, err)) return false;
  for (steps_ = 0; steps_ < maxSteps; ++steps_) {
    bool done = false;
    if (!step(&done, err)) return false;
    if (done) { *finished = true; return true; }
  }
  return true;  // budget exhausted: caller decides whether that is acceptable
}

bool Vm::step(bool* done, std::string* err) {
  Insn in;
  if (!pack_.insnAt(pc_, &in)) { *err = "pc out of range " + std::to_string(pc_); return false; }
  ++pc_;

  switch (in.op) {
    case kSay: {
      std::string text;
      if (!pack_.renderSay(in.a, in.imm, in.imm2, store_, &text, err)) return false;
      if (interactive_) {
        if (!screen_.empty()) screen_ += "\n";
        screen_ += text;
        if (screen_.size() > 900) yielded_ = true;  // page full: let the reader draw
      } else if (!silent_ && cb_.onSay && !cb_.onSay(text)) {
        *done = true;
      }
      break;
    }
    case kLineBreak:
      if (interactive_) {
        if (!screen_.empty()) screen_ += "\n";
      } else if (!silent_ && cb_.onSay && !cb_.onSay("")) {
        *done = true;
      }
      break;
    case kPageBreak:
      if (interactive_) {
        if (!screen_.empty() || chartReady_ || imageIdx_ >= 0) yielded_ = true;
      } else if (!silent_ && cb_.onPage) {
        cb_.onPage();
      }
      break;
    case kSet:
    case kTempInit: {
      if (in.a >= vars_.size()) { *err = "variable index out of range"; return false; }
      Value v;
      if (!eval(in.imm, &v, err)) return false;
      vars_[in.a] = std::move(v);
      break;
    }
    case kRand:
      if (in.a >= vars_.size()) { *err = "variable index out of range"; return false; }
      vars_[in.a] = Value::Num(randBetween(int(in.imm), int(in.imm2)));
      break;
    case kSetDyn:
    case kRandDyn: {
      Value nv;
      if (!eval(in.imm, &nv, err)) return false;
      const std::string name = jsStr(nv);
      // Real variables win; the array map only covers indices the pack never
      // declared as variables (out of range).
      const int64_t realIdx = pack_.varByName(name);
      Value* slot = realIdx < 0 ? dynSlot(name) : nullptr;
      if (slot) {
        if (in.op == kSetDyn) {
          Value v;
          if (!eval(in.imm2, &v, err)) return false;
          *slot = std::move(v);
        } else {
          const int16_t lo = int16_t(in.imm2 & 0xFFFF);
          const int16_t hi = int16_t((in.imm2 >> 16) & 0xFFFF);
          *slot = Value::Num(randBetween(lo, hi));
        }
        break;
      }
      const int64_t idx = realIdx;
      if (idx < 0 || size_t(idx) >= vars_.size()) {
        *err = "Non-existent variable '" + name + "'";
        return false;
      }
      if (in.op == kSetDyn) {
        Value v;
        if (!eval(in.imm2, &v, err)) return false;
        vars_[size_t(idx)] = std::move(v);
      } else {
        const int16_t lo = int16_t(in.imm2 & 0xFFFF);
        const int16_t hi = int16_t((in.imm2 >> 16) & 0xFFFF);
        vars_[size_t(idx)] = Value::Num(randBetween(lo, hi));
      }
      break;
    }
    case kGotoDyn:
    case kGosubDyn: {
      Value nv;
      if (!eval(in.imm, &nv, err)) return false;
      const std::string label = jsStr(nv);
      const int64_t at = pack_.labelPc(scene_, label, err);
      if (at < 0) { *err = "label '" + label + "' not in scene"; return false; }
      if (in.op == kGosubDyn) callStack_.push_back(Frame{scene_, pc_, {}});
      pc_ = uint32_t(at);
      break;
    }
    case kGosubSceneDyn:
    case kGotoSceneDyn: {
      Value nv;
      if (!eval(in.imm, &nv, err)) return false;
      const std::string want = jsStr(nv);
      int64_t found = -1;
      for (uint32_t i = 0; i < pack_.sceneCount(); ++i) {
        Scene sc;
        std::string nm;
        if (!pack_.sceneAt(i, &sc) || !pack_.strAt(sc.name, &nm)) break;
        if (nm == want) { found = int64_t(i); break; }
      }
      if (found < 0) { *err = "scene '" + want + "' not found"; return false; }
      if (in.op == kGosubSceneDyn) {
        Frame f{scene_, pc_, std::move(pendingArgs_)};
        pendingArgs_.clear();
        callStack_.push_back(std::move(f));
      }
      if (!enterScene(uint32_t(found), kNoStr, err)) return false;
      break;
    }
    case kIf: {
      bool t = false;
      if (!truth(in.imm, &t, err)) return false;
      if (!t) pc_ = in.imm2;
      break;
    }
    case kElse:
      pc_ = in.imm;
      break;
    case kGoto:
      pc_ = in.imm;
      break;
    case kGosub:
      callStack_.push_back(Frame{scene_, pc_, std::move(pendingArgs_)});
      pendingArgs_.clear();
      pc_ = in.imm;
      break;
    case kReturn:
      // *return tanpa gosub: mesin asli memperlakukannya seperti *finish, yaitu
      // lanjut ke scene berikutnya di *scene_list (POMA memakai pola ini di
      // prologue). Kalau scene ini tidak ada di daftar, barulah cerita berakhir.
      if (callStack_.empty()) {
        if (!advanceScene(done, err)) return false;
        break;
      }
      scene_ = callStack_.back().scene;
      pc_ = callStack_.back().pc;
      callStack_.pop_back();
      break;
    case kGotoScene:
      if (!enterScene(in.a, in.imm, err)) return false;
      break;
    case kGosubScene: {
      Frame f{scene_, pc_, std::move(pendingArgs_)};
      pendingArgs_.clear();
      callStack_.push_back(std::move(f));
      if (!enterScene(in.a, in.imm, err)) return false;
      break;
    }
    case kPushArg: {
      Value v;
      if (!eval(in.imm, &v, err)) return false;
      pendingArgs_.push_back(std::move(v));
      break;
    }
    case kParams:
      if (!bindParams(in.imm, err)) return false;
      break;
    case kChoice: {
      if (!pack_.optionsAt(in.imm, in.imm2, &opts_)) { *err = "option table out of range"; return false; }
      const uint32_t choicePc = pc_ - 1;
      std::vector<std::string> shown;
      std::vector<bool> selectable;
      std::vector<uint32_t> target;
      for (uint32_t i = 0; i < opts_.size(); ++i) {
        const Opt& o = opts_[i];
        const auto key = std::make_pair(choicePc, i);
        const bool wasUsed = std::find(used_.begin(), used_.end(), key) != used_.end();
        if ((o.flags & kHideReuse) && wasUsed) continue;
        if (o.flags & kHasCond) {
          bool t = false;
          if (!truth(o.cond, &t, err)) return false;
          if (!t) continue;
        }
        std::string text;
        if (!pack_.strAt(o.text, &text)) { *err = "option text out of range"; return false; }
        shown.push_back(std::move(text));
        selectable.push_back(!((o.flags & kDisableReuse) && wasUsed));
        target.push_back(o.target);
      }
      if (shown.empty()) { *done = true; break; }
      if (interactive_) {
        shown_ = std::move(shown);
        sel_ = std::move(selectable);
        target_ = std::move(target);
        choicePc_ = choicePc;
        optIdx_.clear();
        uint32_t seenIdx = 0;
        for (uint32_t i = 0; i < opts_.size(); ++i) {
          const Opt& o = opts_[i];
          const auto key = std::make_pair(choicePc, i);
          const bool wasUsed = std::find(used_.begin(), used_.end(), key) != used_.end();
          if ((o.flags & kHideReuse) && wasUsed) continue;
          if (o.flags & kHasCond) {
            bool t = false;
            if (!truth(o.cond, &t, err)) return false;
            if (!t) continue;
          }
          optIdx_.push_back(i);
          ++seenIdx;
        }
        (void)seenIdx;
        choicesReady_ = true;
        yielded_ = true;
        break;
      }
      int pick = 0;
      if (cb_.onChoice) pick = cb_.onChoice(shown, selectable);
      if (pick < 0) { *done = true; break; }
      if (size_t(pick) >= shown.size()) pick = int(shown.size()) - 1;
      // Map the visible index back to the option index for reuse bookkeeping.
      uint32_t realIdx = 0, seen = 0;
      for (uint32_t i = 0; i < opts_.size(); ++i) {
        const Opt& o = opts_[i];
        const auto key = std::make_pair(choicePc, i);
        const bool wasUsed = std::find(used_.begin(), used_.end(), key) != used_.end();
        if ((o.flags & kHideReuse) && wasUsed) continue;
        if (o.flags & kHasCond) {
          bool t = false;
          if (!truth(o.cond, &t, err)) return false;
          if (!t) continue;
        }
        if (int(seen) == pick) { realIdx = i; break; }
        ++seen;
      }
      used_.emplace_back(choicePc, realIdx);
      pc_ = target[size_t(pick)];
      break;
    }
    case kEnd:
    case kFinish:
      if (statsActive_) {
        if (interactive_ && (!screen_.empty() || chartReady_ || imageIdx_ >= 0)) {
          --pc_;
          yielded_ = true;
          return true;
        }
        exitStats();
        yielded_ = true;
        return true;
      }
      return advanceScene(done, err);
    case kAbort:
      if (statsActive_) {
        if (interactive_ && (!screen_.empty() || chartReady_ || imageIdx_ >= 0)) {
          --pc_;
          yielded_ = true;
          return true;
        }
        exitStats();
        yielded_ = true;
        return true;
      }
      *done = true;
      break;
    case kInputText:
    case kInputNumber: {
      if (!interactive_) {  // headless runs have nobody to type
        ++unsupported_;
        break;
      }
      if (in.a >= vars_.size()) { *err = "input target variable out of range"; return false; }
      input_.numeric = in.op == kInputNumber;
      input_.varIndex = in.a;
      input_.prompt = screen_;
      screen_.clear();
      pack_.varName(in.a, &input_.varName);
      input_.min = 0;
      input_.max = 100;
      if (input_.numeric) {
        Value lo, hi;
        if (!eval(in.imm, &lo, err) || !eval(in.imm2, &hi, err)) return false;
        input_.min = lo.kind == Value::kStr ? std::atof(lo.cStr()) : lo.num;
        input_.max = hi.kind == Value::kStr ? std::atof(hi.cStr()) : hi.num;
        if (input_.max < input_.min) std::swap(input_.min, input_.max);
      }
      inputReady_ = true;
      yielded_ = true;
      break;
    }
    case kMeta:
      break;  // judul/penulis sudah dibaca Pack2::open()
    case kArrayDecl: {
      std::string spec;
      if (!pack_.strAt(in.imm, &spec)) { *err = "array spec out of range"; return false; }
      const size_t a1 = spec.find('\x1f');
      const size_t a2 = a1 == std::string::npos ? std::string::npos : spec.find('\x1f', a1 + 1);
      if (a1 == std::string::npos) { *err = "bad array spec"; return false; }
      ArrayDef def;
      def.count = uint32_t(std::atoi(spec.substr(a1 + 1).c_str()));
      const std::string dv = a2 == std::string::npos ? std::string() : spec.substr(a2 + 1);
      if (dv == "true") def.def = Value::Bool(true);
      else if (dv == "false") def.def = Value::Bool(false);
      else if (!dv.empty() && (std::isdigit(static_cast<unsigned char>(dv[0])) || dv[0] == '-' ||
                               dv[0] == '.'))
        def.def = Value::Num(std::atof(dv.c_str()));
      else if (!dv.empty())
        def.def = Value::Str(dv);
      else
        def.def = Value::Num(0);
      upsertPair(arrays_, spec.substr(0, a1), std::move(def));
      break;
    }
    case kStatChart: {
      std::string spec;
      if (!pack_.strAt(in.imm, &spec)) { *err = "stat_chart spec out of range"; return false; }
      // Lines: "percent <var> <label>", "opposed_pair <var>" + <left> + <right>,
      // "text <var> <label>". Appends so multiple *stat_chart blocks on one screen
      // combine with surrounding narration and choices.
      std::vector<std::string> lines;
      size_t begin = 0;
      while (begin <= spec.size()) {
        size_t end = spec.find('\n', begin);
        if (end == std::string::npos) end = spec.size();
        std::string ln = spec.substr(begin, end - begin);
        while (!ln.empty() && (ln.front() == ' ' || ln.front() == '\t')) ln.erase(ln.begin());
        while (!ln.empty() && (ln.back() == ' ' || ln.back() == '\t')) ln.pop_back();
        if (!ln.empty()) lines.push_back(ln);
        if (end == spec.size()) break;
        begin = end + 1;
      }
      auto rawValueOf = [&](const std::string& name, Value* out) -> bool {
        const int64_t idx = pack_.varByName(name);
        if (idx >= 0 && uint32_t(idx) < vars_.size()) {
          *out = vars_[uint32_t(idx)];
          return true;
        }
        if (Value* dyn = dynSlot(name)) {
          *out = *dyn;
          return true;
        }
        return false;
      };
      auto toNum = [](const Value& v) -> double {
        return v.kind == Value::kStr ? std::atof(v.cStr())
                                     : (v.kind == Value::kBool ? (v.boolean ? 1.0 : 0.0) : v.num);
      };
      auto prettifyVar = [](const std::string& var) -> std::string {
        std::string out;
        out.reserve(var.size());
        bool up = true;
        for (char c : var) {
          if (c == '_') {
            out += ' ';
            up = true;
            continue;
          }
          out += up ? char(std::toupper(static_cast<unsigned char>(c))) : c;
          up = false;
        }
        return out;
      };
      auto startsWithChartCmd = [](const std::string& s) -> bool {
        for (const char* cmd : {"opposed_pair", "percent", "text"}) {
          const size_t n = std::strlen(cmd);
          if (s.compare(0, n, cmd) == 0 && (s.size() == n || s[n] == ' ' || s[n] == '\t')) {
            return true;
          }
        }
        return false;
      };
      auto evalInlineText = [&](const std::string& raw) -> std::string {
        std::string s = raw;
        if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
          s = s.substr(1, s.size() - 2);
        }
        std::string out;
        out.reserve(s.size());
        size_t p = 0;
        while (p < s.size()) {
          if (s[p] == '$' && (s.compare(p, 2, "${") == 0 || s.compare(p, 3, "$!{") == 0 ||
                              s.compare(p, 4, "$!!{") == 0)) {
            size_t brace = s.find('{', p);
            size_t endb = s.find('}', brace + 1);
            if (endb != std::string::npos) {
              std::string vn = s.substr(brace + 1, endb - brace - 1);
              for (char& ch : vn) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
              Value v;
              std::string rep = rawValueOf(vn, &v) ? jsStr(v) : std::string();
              if (s.compare(p, 4, "$!!{") == 0) {
                for (char& ch : rep) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
              } else if (s.compare(p, 3, "$!{") == 0 && !rep.empty()) {
                rep[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(rep[0])));
              }
              out += rep;
              p = endb + 1;
              continue;
            }
          }
          out.push_back(s[p++]);
        }
        return out;
      };
      auto evalNumExpr = [&](const std::string& expr, double* outNum) -> bool {
        struct Parser {
          const std::string& s;
          size_t pos = 0;
          const decltype(rawValueOf)& lookup;
          const decltype(toNum)& numOf;
          void ws() {
            while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t')) ++pos;
          }
          bool parseExpr(double* v) {
            if (!parseTerm(v)) return false;
            for (;;) {
              ws();
              if (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) {
                char op = s[pos++];
                double r = 0;
                if (!parseTerm(&r)) return false;
                *v = (op == '+') ? (*v + r) : (*v - r);
              } else break;
            }
            return true;
          }
          bool parseTerm(double* v) {
            if (!parseFactor(v)) return false;
            for (;;) {
              ws();
              if (pos < s.size() && (s[pos] == '*' || s[pos] == '/')) {
                char op = s[pos++];
                double r = 0;
                if (!parseFactor(&r)) return false;
                if (op == '*') *v *= r;
                else *v = (r == 0.0) ? 0.0 : (*v / r);
              } else break;
            }
            return true;
          }
          bool parseFactor(double* v) {
            ws();
            if (pos >= s.size()) return false;
            if (s[pos] == '-') { ++pos; if (!parseFactor(v)) return false; *v = -(*v); return true; }
            if (s[pos] == '(') {
              ++pos;
              if (!parseExpr(v)) return false;
              ws();
              if (pos < s.size() && s[pos] == ')') ++pos;
              return true;
            }
            if ((s[pos] >= '0' && s[pos] <= '9') || s[pos] == '.') {
              char* endp = nullptr;
              *v = std::strtod(s.c_str() + pos, &endp);
              if (endp == s.c_str() + pos) return false;
              pos = static_cast<size_t>(endp - s.c_str());
              return true;
            }
            if (std::isalpha(static_cast<unsigned char>(s[pos])) || s[pos] == '_') {
              size_t st = pos;
              while (pos < s.size() && (std::isalnum(static_cast<unsigned char>(s[pos])) || s[pos] == '_')) ++pos;
              std::string id = s.substr(st, pos - st);
              for (char& ch : id) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
              ws();
              if (pos < s.size() && s[pos] == '(') {
                ++pos;
                double arg = 0;
                if (!parseExpr(&arg)) return false;
                ws();
                if (pos < s.size() && s[pos] == ')') ++pos;
                if (id == "round") *v = std::round(arg);
                else if (id == "floor") *v = std::floor(arg);
                else if (id == "ceil") *v = std::ceil(arg);
                else *v = arg;
                return true;
              }
              Value vv;
              if (!lookup(id, &vv)) return false;
              *v = numOf(vv);
              return true;
            }
            return false;
          }
        } p{expr, 0, rawValueOf, toNum};
        return p.parseExpr(outNum);
      };
      for (size_t i = 0; i < lines.size(); ++i) {
        std::string kind, rest;
        const size_t sp = lines[i].find_first_of(" \t");
        if (sp == std::string::npos) { kind = lines[i]; }
        else { kind = lines[i].substr(0, sp); rest = lines[i].substr(sp + 1); }
        while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) rest.erase(rest.begin());

        if (kind == "percent") {
          size_t tokEnd = 0;
          int pDepth = 0;
          while (tokEnd < rest.size()) {
            const char ch = rest[tokEnd];
            if (ch == '(') ++pDepth;
            else if (ch == ')' && pDepth > 0) --pDepth;
            else if ((ch == ' ' || ch == '\t') && pDepth == 0) break;
            ++tokEnd;
          }
          const std::string exprTok = rest.substr(0, tokEnd);
          std::string lbl = (tokEnd < rest.size()) ? rest.substr(tokEnd + 1) : std::string();
          while (!lbl.empty() && (lbl.front() == ' ' || lbl.front() == '\t')) lbl.erase(lbl.begin());
          double pctVal = 0.0;
          Value val;
          if (exprTok.find('(') != std::string::npos) {
            if (!evalNumExpr(exprTok, &pctVal)) continue;
          } else if (rawValueOf(exprTok, &val)) {
            pctVal = toNum(val);
          } else {
            continue;
          }
          ChartEntry e;
          e.kind = ChartEntry::kPercent;
          e.opposed = false;
          e.label = lbl.empty() ? prettifyVar(exprTok) : evalInlineText(lbl);
          e.value = pctVal;
          chart_.push_back(std::move(e));
        } else if (kind == "text") {
          if (!rest.empty() && rest[0] == '(') {
            bool inQ = false;
            int depth = 0;
            size_t closePos = std::string::npos;
            for (size_t q = 0; q < rest.size(); ++q) {
              const char ch = rest[q];
              if (ch == '"' && (q == 0 || rest[q - 1] != '\\')) inQ = !inQ;
              else if (!inQ) {
                if (ch == '(') ++depth;
                else if (ch == ')' && --depth == 0) { closePos = q; break; }
              }
            }
            if (closePos != std::string::npos) {
              std::string exprInner = rest.substr(1, closePos - 1);
              while (!exprInner.empty() && (exprInner.front() == ' ' || exprInner.front() == '\t')) {
                exprInner.erase(exprInner.begin());
              }
              while (!exprInner.empty() && (exprInner.back() == ' ' || exprInner.back() == '\t')) {
                exprInner.pop_back();
              }
              std::string lbl = rest.substr(closePos + 1);
              while (!lbl.empty() && (lbl.front() == ' ' || lbl.front() == '\t')) lbl.erase(lbl.begin());
              ChartEntry e;
              e.kind = ChartEntry::kText;
              e.opposed = false;
              e.label = lbl;
              e.textValue = evalInlineText(exprInner);
              chart_.push_back(std::move(e));
              continue;
            }
          }
          const size_t sp2 = rest.find_first_of(" \t");
          const std::string var = sp2 == std::string::npos ? rest : rest.substr(0, sp2);
          Value val;
          if (!rawValueOf(var, &val)) continue;
          ChartEntry e;
          e.kind = ChartEntry::kText;
          e.opposed = false;
          e.label = sp2 == std::string::npos ? prettifyVar(var) : rest.substr(sp2 + 1);
          e.textValue = jsStr(val);
          chart_.push_back(std::move(e));
        } else if (kind == "opposed_pair") {
          Value val;
          if (!rawValueOf(rest, &val)) continue;
          ChartEntry e;
          e.kind = ChartEntry::kOpposed;
          e.opposed = true;
          e.value = toNum(val);
          // The next two lines are the labels for the two ends.
          if (i + 1 < lines.size()) e.left = lines[++i];
          if (i + 1 < lines.size()) e.right = lines[++i];
          if (startsWithChartCmd(e.left)) { e.left.clear(); --i; }
          else if (startsWithChartCmd(e.right)) { e.right.clear(); --i; }
          chart_.push_back(std::move(e));
        }
      }
      if (chart_.empty()) {
        ++unsupported_;
        break;
      }
      for (auto& e : chart_) {
        if (e.kind == ChartEntry::kText) continue;
        if (e.value < 0) e.value = 0;
        if (e.value > 100) e.value = 100;
      }
      if (interactive_) {
        chartReady_ = true;
      }
      break;
    }
    case kImage:
      if (interactive_ && !silent_ && in.a < pack_.imageCount()) {
        if (statsActive_) {
          ChartEntry e;
          e.kind = ChartEntry::kBanner;
          e.imageIdx = static_cast<int32_t>(in.a);
          e.align = static_cast<uint8_t>(in.imm2 & 3u);
          chart_.push_back(std::move(e));
          chartReady_ = true;
        } else {
          imageIdx_ = static_cast<int32_t>(in.a);
          imageAlign_ = static_cast<uint8_t>(in.imm2 & 3u);
        }
      }
      break;
    case kUnsupported: {
      ++unsupported_;
      std::string kind, arg;
      pack_.strAt(in.a, &kind);
      pack_.strAt(in.imm, &arg);
      if (!silent_ && cb_.onUnsupported) cb_.onUnsupported(kind, arg);
      break;
    }
    default:
      *err = "unknown opcode " + std::to_string(in.op);
      return false;
  }
  return true;
}

}  // namespace vnp2
