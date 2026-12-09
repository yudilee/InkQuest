// trace_main.cpp - host harness: runs a v2 pack and prints the same trace format
// as cs-poma/csrun.py, so the two can be diffed without a device or a screen.
//
//   ./vn2trace pack.vnpack --scene intro --picks 0,1,0 --max-steps 500 --seed 1
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "../../src/vn/v2/CsVm.h"
#include "../../src/vn/v2/VnPack2.h"

namespace {

class FileSource : public vnp2::Source {
 public:
  explicit FileSource(const char* path) : f_(std::fopen(path, "rb")) {
    if (f_) {
      std::fseek(f_, 0, SEEK_END);
      size_ = uint64_t(std::ftell(f_));
      std::fseek(f_, 0, SEEK_SET);
    }
  }
  ~FileSource() override { if (f_) std::fclose(f_); }
  bool ok() const { return f_ != nullptr; }
  uint64_t size() const override { return size_; }
  bool readAt(uint64_t off, void* dst, uint32_t len) override {
    if (!f_) return false;
    if (std::fseek(f_, long(off), SEEK_SET) != 0) return false;
    return std::fread(dst, 1, len, f_) == len;
  }

 private:
  FILE* f_ = nullptr;
  uint64_t size_ = 0;
};

void escapeNL(std::string* s) {
  std::string out;
  out.reserve(s->size());
  for (char c : *s) {
    if (c == '\n') out += "\\n";
    else out += c;
  }
  *s = std::move(out);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: %s pack.vnpack [--scene name] [--picks a,b] [--max-steps n] [--seed n]\n", argv[0]);
    return 2;
  }
  std::string scene = "startup";
  std::string picksArg;
  uint32_t maxSteps = 20000;
  uint64_t seed = 1;
  for (int i = 2; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--scene") && i + 1 < argc) scene = argv[++i];
    else if (!std::strcmp(argv[i], "--picks") && i + 1 < argc) picksArg = argv[++i];
    else if (!std::strcmp(argv[i], "--max-steps") && i + 1 < argc) maxSteps = uint32_t(std::atoi(argv[++i]));
    else if (!std::strcmp(argv[i], "--seed") && i + 1 < argc) seed = uint64_t(std::atoll(argv[++i]));
  }

  std::vector<int> picks;
  {
    size_t pos = 0;
    while (pos < picksArg.size()) {
      size_t comma = picksArg.find(',', pos);
      if (comma == std::string::npos) comma = picksArg.size();
      const std::string piece = picksArg.substr(pos, comma - pos);
      if (!piece.empty()) picks.push_back(std::atoi(piece.c_str()));
      pos = comma + 1;
    }
  }

  FileSource src(argv[1]);
  if (!src.ok()) { std::fprintf(stderr, "cannot open %s\n", argv[1]); return 2; }
  vnp2::Pack2 pack;
  std::string err;
  if (!pack.open(src, &err)) { std::fprintf(stderr, "open: %s\n", err.c_str()); return 2; }

  size_t pickAt = 0;
  std::string sceneName;
  bool finished = false;

  vnp2::Callbacks cb;
  cb.onScene = [&](const std::string& name) {
    sceneName = name;
    std::printf("SCENE|%s\n", name.c_str());
  };
  cb.onSay = [&](const std::string& text) {
    std::string t = text;
    escapeNL(&t);
    std::printf("SAY|%s\n", t.c_str());
    return true;
  };
  cb.onPage = [&]() { std::printf("PAGE\n"); };
  cb.onChoice = [&](const std::vector<std::string>& options, const std::vector<bool>&) {
    std::printf("OPTS|%zu|", options.size());
    for (size_t i = 0; i < options.size(); ++i) {
      if (i) std::printf("\t");
      std::string t = options[i];
      escapeNL(&t);
      std::printf("%s", t.c_str());
    }
    std::printf("\n");
    int pick = 0;
    if (pickAt < picks.size()) pick = picks[pickAt++];
    if (pick >= int(options.size())) pick = int(options.size()) - 1;
    std::printf("PICK|%d\n", pick);
    return pick;
  };
  cb.onUnsupported = [&](const std::string& kind, const std::string&) {
    if (kind == "input") std::printf("INPUT|?\n");
    else std::printf("UNSUPPORTED|%s\n", kind.c_str());
  };

  vnp2::Vm vm(pack, cb);
  vm.setSeed(seed);
  if (!vm.run(scene, maxSteps, &finished, &err)) {
    // Dead references in this corpus are expected; both engines must stop at the
    // same point, so the failure is reduced to a short code the diff can compare.
    std::string code = "other";
    if (err.find("not in scene") != std::string::npos) code = "label-missing";
    else if (err.find("Non-existent variable") != std::string::npos) code = "no-var";
    else if (err.find("not found") != std::string::npos) code = "scene-missing";
    std::printf("ERR|%s\n", code.c_str());
    std::fprintf(stderr, "raw: %s\n", err.c_str());
    std::fprintf(stderr, "run: %s\n", err.c_str());
    return 0;
  }
  if (finished) std::printf("END|%s\n", sceneName.c_str());
  else std::printf("STOP|max-steps\n");

  std::fprintf(stderr, "insn cache: %u hits, %u reads; unsupported %u\n",
               pack.insnCacheHits(), pack.insnReads(), vm.unsupportedCount());
  return 0;
}
