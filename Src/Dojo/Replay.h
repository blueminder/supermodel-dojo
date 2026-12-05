#pragma once

#include <fstream>
#include <iomanip>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <cstdint>
#include <string>
#include <vector>

namespace Dojo::Replay {
  struct ReplayHeader
  {
    bool valid = false;
    std::string game_name;
    std::string player1;
    std::string player2;
    uint32_t frame_count = 0;
    // version 5+ header
    uint32_t ppc_frequency_mhz = 0;
    uint32_t refresh_rate_millihz = 0;
    // version 6+ header: BLAKE3 hex of the ROM zip, empty when absent
    std::string rom_hash;
  };

  std::string currentISO8601TimeUTC();

  std::vector<uint8_t> BuildHeaderMessage(const std::string& game_name);
  std::vector<uint8_t> BuildPlayerInfoMessage();

  std::string CreateReplayFile(const std::string& game_name, const std::string& state_path);
  void AppendHeaderToFile(const std::string& game_name);
  void AppendPlayerInfoToFile();
  void AppendFrameToFile(const std::string& frame);
  void FinalizeRecording();
  void ValidateFinalFrame();
  void NormalizeLegacyKeys();
  void LoadFile(const std::string& path);

  ReplayHeader ReadReplayHeader(const std::string& path);
  uint32_t GetReplayFrameCount(const std::string& path);
  std::string GetStatePath();

  std::string ResolveReplayRom(const std::string& replay_path, const std::string& rom_dir);

  std::string Blake3FileHex(const std::string& path);

  std::string Takeover(int player);
  inline bool p1_override = false;
  inline bool p2_override = false;

  inline std::string file_path;
  inline std::string clip_state;

  inline std::string rom_path;

  // last recorded frame; playback stops after it executes
  inline uint32_t final_frame = 0;

  inline uint32_t header_version = 0;
  inline uint32_t header_version_current = 7;
} // namespace Dojo::Replay
