// T-090. Create a reproducible repository asset, then time the real ZIP writer
// with the same manifest, file order, compression decisions and source bytes.
#include "am/storage/repository/repository.hpp"
#include "am/storage/asset_zip/writer.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace am;
using namespace am::repository;
using namespace am::asset_zip;

template<class T> T checked(Result<T> result) {
  if (!result) throw std::runtime_error(to_log_string(result.error()));
  return std::move(result).value();
}
void checked(Result<void> result) {
  if (!result) throw std::runtime_error(to_log_string(result.error()));
}

std::string id(unsigned n) {
  return "00000090-0000-4000-8000-" + std::to_string(100000000000ULL + n);
}

// Threshold probe: identical STL prefixes, including a below-threshold control.
void blocks(const fs::path& input) {
  std::vector<std::byte> data(32 << 20);
  std::ifstream in(input / "model0.stl", std::ios::binary);
  in.exceptions(std::ios::badbit | std::ios::failbit);
  in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
  for (unsigned mib : {4u, 8u, 16u, 32u}) {
    std::vector<std::byte> reference;
    for (int repeat = 0; repeat < 3; ++repeat) {
      for (unsigned slots : {1u, 2u, 6u}) {
        auto sink = std::make_shared<MemorySink>();
        WriterOptions opt;
        opt.cpu_slots = slots;
        auto start = std::chrono::steady_clock::now();
        auto writer = checked(ZipWriter::create(sink, opt));
        EntryOptions entry;
        entry.uncompressed_size = mib << 20;
        auto stream = checked(writer.begin_entry("content/model.stl", entry));
        checked(stream.write(std::span(data).first(mib << 20)));
        auto written = checked(stream.finish());
        checked(writer.finish());
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        if (reference.empty()) reference.assign(sink->bytes().begin(), sink->bytes().end());
        if (!std::ranges::equal(reference, sink->bytes())) throw std::runtime_error("Non-deterministic ZIP");
        std::cout << mib << ' ' << slots << ' ' << written.compressed_size << ' ' << seconds << std::endl;
      }
    }
  }
}

int main(int argc, char** argv) try {
  if (argc == 3 && std::string_view(argv[2]) == "blocks") {
    blocks(argv[1]);
    return 0;
  }
  if (argc != 4) return 2;
  const fs::path input = argv[1], root = argv[2];
  const bool reference = std::string_view(argv[3]) == "reference";
  const int repeats = reference ? 1 : std::stoi(argv[3]);
  RepositoryOptions options;
  options.application_version = "0.1.0-test";
  options.library_id = id(0);
  options.clock = [] { return std::chrono::system_clock::time_point(std::chrono::seconds(1794441600)); };
  auto repo = checked(AssetRepository::open_isolated(root, options));
  CreateRequest request;
  request.asset_id = id(1);
  request.op_id = id(2);
  request.metadata = Json{{"title","Synthetic mesh"}};
  AddFiles add;
  add.input = {{"id",id(3)}, {"imported_at","2026-11-12T00:00:00.000Z"},
               {"mode","strict"}, {"completeness","complete"}, {"objects",Json::array()}, {"entries",Json::array()}};
  std::vector<fs::path> files;
  for (const auto& item : fs::directory_iterator(input)) files.push_back(item.path());
  std::sort(files.begin(), files.end());
  unsigned next = 4;
  for (const auto& path : files) {
    FileInput file;
    file.source = path;
    file.path = path.filename().string();
    file.file_id = id(next++);
    add.files.push_back(file);
  }
  request.files.push_back(std::move(add));
  const auto created = checked(repo.create(request));
  auto snapshot = checked(repo.snapshot(created.ref));
  const auto& entries = snapshot.archive().entries();
  std::array<std::byte, 65536> block{};
  ReadBudget budget(1 << 20);
  auto manifest = checked(snapshot.archive().open_entry(0, budget));
  std::vector<std::byte> text;
  while (auto n = checked(manifest.read(block))) text.insert(text.end(), block.begin(), block.begin() + n);
  constexpr int levels[]{1, 3, 6};
  for (int i = 0; i < (reference ? 1 : repeats * 3); ++i) {
    WriterOptions opt;
    opt.deflate_level = reference ? 6 : levels[(i + i / 3) % 3];
    if (reference) opt.cpu_slots = 6;
    const auto output = root / "writer.zip";
    const auto begin = std::chrono::steady_clock::now();
    auto writer = checked(ZipWriter::create(checked(file_sink(output)), opt));
    for (const auto& entry : entries) {
      EntryOptions settings;
      settings.uncompressed_size = entry.uncompressed_size;
      settings.method = static_cast<CompressionMethod>(entry.method);
      settings.dos_time = DosTime{entry.dos_date, entry.dos_time};
      auto stream = checked(writer.begin_entry(entry.raw_name, settings));
      if (entry.index == 0) checked(stream.write(text));
      else {
        std::ifstream in(input / fs::path(entry.raw_name).filename(), std::ios::binary);
        in.exceptions(std::ios::badbit);
        while (in) {
          in.read(reinterpret_cast<char*>(block.data()), block.size());
          checked(stream.write(std::span(block).first(static_cast<std::size_t>(in.gcount()))));
        }
      }
      checked(stream.finish());
    }
    auto summary = checked(writer.finish());
    double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    std::cout << opt.deflate_level << ' ' << summary.file_size << ' ' << seconds << std::endl;
    if (opt.deflate_level == 6 && i < 3) fs::rename(output, root / "level6.zip");
    else fs::remove(output);
  }
  return 0;
} catch (const std::exception& e) {
  std::cerr << e.what() << '\n';
  return 1;
}
