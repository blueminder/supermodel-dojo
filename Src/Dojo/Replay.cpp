#include "Replay.h"
#include "Dojo.h"
#include "OSD/FileSystemPath.h"
#include <algorithm>
#include <cstdlib>
#include <vector>

extern "C"
{
#include "../../Libraries/blake3/blake3.h"
}

// replay recording state, internal to this file
static uint32_t replay_frame_count;
static Dojo::Message::Writer replay_msg;

std::string Dojo::Replay::Blake3FileHex(const std::string& path)
{
  std::ifstream fin(path, std::ios::in | std::ios::binary);
  if (!fin.is_open())
    return "";

  blake3_hasher hasher;
  blake3_hasher_init(&hasher);

  char buf[65536];
  while (fin)
  {
    fin.read(buf, sizeof buf);
    blake3_hasher_update(&hasher, buf, (size_t)fin.gcount());
  }

  uint8_t digest[BLAKE3_OUT_LEN];
  blake3_hasher_finalize(&hasher, digest, BLAKE3_OUT_LEN);

  static const char hex[] = "0123456789abcdef";
  std::string hex_digest;
  hex_digest.reserve(BLAKE3_OUT_LEN * 2);
  for (uint8_t byte : digest)
  {
    hex_digest += hex[byte >> 4];
    hex_digest += hex[byte & 0xf];
  }
  return hex_digest;
}

std::string Dojo::Replay::currentISO8601TimeUTC()
{
  time_t itt;
  time ( &itt );
#ifndef _MSC_VER
  char buf[128] = { 0 };
  strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%SZ", gmtime(&itt));
  return buf;
#else
  std::ostringstream ss;
  ss << std::put_time(gmtime(&itt), "%FT%TZ");
  return ss.str();
#endif
}

std::string Dojo::Replay::CreateReplayFile(const std::string& game_name, const std::string& state_path)
{
  // create timestamp string, iso8601 format
  std::string timestamp = currentISO8601TimeUTC();
  std::replace(timestamp.begin(), timestamp.end(), ':', '_');
  std::string replays_dir = FileSystemPath::GetPath(FileSystemPath::Replays);
  std::error_code ec;
  std::filesystem::create_directories(replays_dir, ec);
  std::string filename = replays_dir + game_name + '_' + timestamp;

  if (!state_path.empty())
  {
    if (std::filesystem::exists(state_path))
    {
      std::string state_filename = filename + ".st0";
      std::filesystem::copy_file(state_path, state_filename);
    }
  }

  filename.append(".supr");

  // create replay file itself
  file_path = filename;
  std::ofstream file;
  file.open(file_path);

  AppendHeaderToFile(game_name);

  return filename;
}

std::vector<uint8_t> Dojo::Replay::BuildHeaderMessage(const std::string& game_name)
{
  Message::Writer spectate_start;

  spectate_start.AppendHeader(1, SPECTATE_START);

  // version
  spectate_start.AppendInt(header_version_current);
  spectate_start.AppendString(game_name);
  spectate_start.AppendString("Player1");
  spectate_start.AppendString("Player2");

  spectate_start.AppendString(Dojo::quark);
  spectate_start.AppendString(Dojo::match_code);

  // settings used by this session; playback applies them to emulation
  spectate_start.AppendInt(Dojo::ppc_frequency);
  spectate_start.AppendInt(Dojo::refresh_rate_millihz);

  // version 6+: BLAKE3 of the ROM zip; informational, mismatches are warned on playback
  spectate_start.AppendString(Blake3FileHex(Dojo::Replay::rom_path));

  return spectate_start.Msg();
}

void Dojo::Replay::AppendHeaderToFile(const std::string& game_name)
{
  std::ofstream fout(Dojo::Replay::file_path,
    std::ios::out | std::ios::binary | std::ios_base::app);

  std::vector<uint8_t> message = BuildHeaderMessage(game_name);

  fout.write((const char*)message.data(), (std::streamsize)message.size());
  fout.close();
}

std::vector<uint8_t> Dojo::Replay::BuildPlayerInfoMessage()
{
  Message::Writer player_info;
  player_info.AppendHeader(1, PLAYER_INFO);
  player_info.AppendString(std::string("Player1") + std::string("#undefined,0,XX"));
  player_info.AppendString(std::string("Player2") + std::string("#undefined,0,XX"));

  return player_info.Msg();
}

void Dojo::Replay::AppendPlayerInfoToFile()
{
  std::ofstream fout(Dojo::Replay::file_path,
    std::ios::out | std::ios::binary | std::ios_base::app);

  std::vector<uint8_t> message = BuildPlayerInfoMessage();

  fout.write((const char*)message.data(), (std::streamsize)message.size());
  fout.close();
}

void Dojo::Replay::AppendFrameToFile(const std::string& frame)
{
  if (frame.size() == DOJO_FRAME_SIZE)
  {
    // append frame data to replay file
    std::ofstream fout(Dojo::Replay::file_path,
      std::ios::out | std::ios::binary | std::ios_base::app);

    if (replay_frame_count == 0)
    {
      replay_msg = Message::Writer();
      replay_msg.AppendHeader(0, GAME_BUFFER);
      replay_msg.AppendInt(DOJO_FRAME_SIZE);
    }

    replay_msg.AppendContinuousData(frame.data(), DOJO_FRAME_SIZE);
    replay_frame_count++;

    if (replay_frame_count % FRAME_BATCH == 0)
    {
      std::vector<uint8_t> message = replay_msg.Msg();
      fout.write((const char*)message.data(), message.size());

      replay_msg = Message::Writer();
      replay_msg.AppendHeader(0, GAME_BUFFER);
      replay_msg.AppendInt(DOJO_FRAME_SIZE);
    }

    fout.close();
  }
}

void Dojo::Replay::FinalizeRecording()
{
  if (replay_frame_count % FRAME_BATCH != 0)
  {
    std::ofstream fout(Dojo::Replay::file_path,
      std::ios::out | std::ios::binary | std::ios_base::app);

    std::vector<uint8_t> message = replay_msg.Msg();
    fout.write((const char*)message.data(), (std::streamsize)message.size());
  }

  if (replay_frame_count > 0)
    std::cout << "Recording Finalized: " << replay_frame_count << " Input Records" << std::endl;

  replay_frame_count = 0;
  replay_msg = Message::Writer();
}

// header < 5 recordings start at the first recorded key
void Dojo::Replay::NormalizeLegacyKeys()
{
  if (header_version >= 5)
    return;

  std::lock_guard<std::mutex> lock(inputs_mtx);

  uint32_t base[2] = { 0, 0 };
  for (int p = 0; p < 2; p++)
  {
    if (net_inputs[p].empty() || net_inputs[p].begin()->first == 0)
      continue;

    if (net_inputs[p].rbegin()->first - net_inputs[p].begin()->first + 1 != net_inputs[p].size())
      return;

    base[p] = net_inputs[p].begin()->first;
  }

  for (int p = 0; p < 2; p++)
  {
    if (base[p] == 0)
      continue;

    std::map<uint32_t, uint32_t> shifted;
    for (const auto& [k, v] : net_inputs[p])
      shifted.emplace(k - base[p], v);
    net_inputs[p] = std::move(shifted);
  }
}

void Dojo::Replay::ValidateFinalFrame()
{
  final_frame = 0;

  // must start at frame 0: min key 0 and max key size-1 means no gaps
  if (net_inputs[0].empty() || net_inputs[0].begin()->first != 0)
  {
    Dojo::replay_rejected = true;
    return;
  }

  const uint32_t last = net_inputs[0].rbegin()->first;
  if (net_inputs[0].size() != last + 1)
  {
    Dojo::replay_rejected = true;
    return;
  }

  // netplay replays: both players must cover the same complete sequence
  if (net_replay &&
      (net_inputs[1].size() != last + 1 || net_inputs[1].begin()->first != 0))
  {
    Dojo::replay_rejected = true;
    return;
  }

  final_frame = last;
}

void Dojo::Replay::LoadFile(const std::string& path)
{
  if (path.empty())
    return;

  // add string in increments of DOJO_FRAME_SIZE to net_inputs
  std::ifstream fin(path,
    std::ios::in | std::ios::binary);

  char header_buf[DOJO_HEADER_LEN] = { 0 };
  std::vector<uint8_t> body_buf;
  int offset = 0;

  // read messages until file ends
  while (fin)
  {
    // read header
    memset((void*)header_buf, 0, DOJO_HEADER_LEN);
    fin.read(header_buf, DOJO_HEADER_LEN);

    uint32_t body_size = Message::GetSize((uint8_t*)header_buf);
    uint32_t seq = Message::GetSeq((uint8_t*)header_buf);
    uint32_t cmd = Message::GetCmd((uint8_t*)header_buf);

    // read body
    body_buf.resize(body_size);
    fin.read((char*)body_buf.data(), body_size);

    offset = 0;

    Message::ProcessBody(cmd, body_size, (const char*)body_buf.data(), &offset);
  }

  std::cout << "Replay File Loaded: " << path << std::endl;
}

// read game and player names from the first SPECTATE_START message, without LoadFile side effects
Dojo::Replay::ReplayHeader Dojo::Replay::ReadReplayHeader(const std::string& path)
{
  ReplayHeader meta;
  std::ifstream fin(path,
    std::ios::in | std::ios::binary);
  if (!fin.is_open())
    return meta;

  char header_buf[DOJO_HEADER_LEN] = { 0 };
  fin.read(header_buf, DOJO_HEADER_LEN);
  if (fin.gcount() < (std::streamsize)DOJO_HEADER_LEN)
    return meta;

  const uint32_t body_size = Message::GetSize((uint8_t*)header_buf);
  const uint32_t cmd = Message::GetCmd((uint8_t*)header_buf);
  if (cmd != SPECTATE_START || body_size < 4)
    return meta;

  std::vector<char> body(body_size);
  fin.read(body.data(), body_size);
  if (fin.gcount() < (std::streamsize)body_size)
    return meta;

  const char* buffer = body.data();
  int offset = 0;
  auto readInt = [&]() -> uint32_t {
    if (offset + 4 > (int)body_size)
      return 0;
    uint32_t v;
    memcpy(&v, buffer + offset, 4);
    offset += 4;
    return v;
  };
  auto readString = [&]() -> std::string {
    const uint32_t len = readInt();
    if (len > 0 && (int64_t)offset + (int64_t)len <= (int64_t)body_size)
    {
      std::string s(buffer + offset, len);
      offset += len;
      // stored strings carry trailing null byte
      s.erase(std::find(s.begin(), s.end(), '\0'), s.end());
      return s;
    }
    offset = (int)body_size + 1;
    return "";
  };

  const uint32_t version = readInt();
  if (version < 1 || version > header_version_current)
    return meta;

  meta.game_name = readString();
  meta.player1 = readString();
  meta.player2 = readString();

  if (version >= 5)
  {
    readString(); // quark
    readString(); // matchcode
    meta.ppc_frequency_mhz = readInt();
    meta.refresh_rate_millihz = readInt();
  }

  if (version >= 6)
    meta.rom_hash = readString();

  if (offset <= (int)body_size)
    meta.valid = true;

  return meta;
}

// count game frames by scanning message headers, skipping message bodies;
// frame byte 0 is the player index, so max frames per player gives game frames
uint32_t Dojo::Replay::GetReplayFrameCount(const std::string& path)
{
  std::ifstream fin(path,
    std::ios::in | std::ios::binary);
  if (!fin.is_open())
    return 0;

  fin.seekg(0, std::ios_base::end);
  const std::streamoff file_size = fin.tellg();
  fin.seekg(0, std::ios_base::beg);
  if (!fin.good() || file_size < DOJO_HEADER_LEN)
    return 0;

  uint32_t player_frames[2] = { 0, 0 };
  char header_buf[DOJO_HEADER_LEN] = { 0 };
  std::vector<char> body;
  std::streamoff pos = 0;

  while (pos + (std::streamoff)DOJO_HEADER_LEN <= file_size)
  {
    fin.read(header_buf, DOJO_HEADER_LEN);
    if (fin.gcount() != (std::streamsize)DOJO_HEADER_LEN)
      break;
    pos += DOJO_HEADER_LEN;

    const uint32_t body_size = Message::GetSize((uint8_t*)header_buf);
    const uint32_t cmd = Message::GetCmd((uint8_t*)header_buf);

    // guard against truncated or corrupt files
    if (body_size > file_size - pos)
      break;

    if (cmd == GAME_BUFFER && body_size > 4)
    {
      body.resize(body_size);
      fin.read(body.data(), body_size);
      if (fin.gcount() != (std::streamsize)body_size)
        break;

      const uint32_t frame_size = (uint32_t)(uint8_t)body[0] | ((uint32_t)(uint8_t)body[1] << 8) |
        ((uint32_t)(uint8_t)body[2] << 16) | ((uint32_t)(uint8_t)body[3] << 24);

      if (frame_size == 0 || frame_size > (uint32_t)body_size)
        break;

      const uint32_t num_frames = (body_size - 4) / frame_size;
      for (uint32_t i = 0; i < num_frames; i++)
      {
        const uint32_t player = (uint32_t)(uint8_t)body[4 + i * frame_size];
        if (player < 2)
          player_frames[player]++;
      }
    }
    else
    {
      // skip the message body
      fin.seekg(pos + body_size);
      if (!fin.good())
        break;
    }
    pos += body_size;
  }

  return std::max(player_frames[0], player_frames[1]);
}

std::string Dojo::Replay::ResolveReplayRom(const std::string& replay_path, const std::string& rom_dir)
{
  ReplayHeader header = ReadReplayHeader(replay_path);
  if (!header.valid || header.game_name.empty() || rom_dir.empty())
    return "";

  // candidates: (order, path); order 0 is the plain zip, N+1 the ".N" variants
  std::vector<std::pair<unsigned, std::string>> candidates;
  std::error_code ec;
  for (std::filesystem::directory_iterator it(rom_dir, ec), end; !ec && it != end; it.increment(ec))
  {
    std::error_code ec2;
    if (!it->is_regular_file(ec2) || ec2)
      continue;
    if (it->path().extension().string() != ".zip")
      continue;
    const std::string stem = it->path().stem().string();
    if (stem == header.game_name)
      candidates.emplace_back(0u, it->path().string());
    else
    {
      // variant: exactly one all-digits suffix after the last dot
      const size_t dot = stem.find_last_of('.');
      if (dot == std::string::npos)
        continue;
      const std::string suffix = stem.substr(dot + 1);
      if (suffix.find_first_not_of("0123456789") != std::string::npos ||
          stem.substr(0, dot) != header.game_name)
        continue;
      candidates.emplace_back((unsigned)std::strtoul(suffix.c_str(), nullptr, 10) + 1,
                               it->path().string());
    }
  }
  if (candidates.empty())
    return "";

  std::sort(candidates.begin(), candidates.end());

  // version 6+: prefer candidate matching recorded ROM hash
  if (!header.rom_hash.empty())
  {
    for (const auto &candidate : candidates)
    {
      if (Blake3FileHex(candidate.second) == header.rom_hash)
        return candidate.second;
    }
  }
  return candidates.begin()->second;
}

std::string Dojo::Replay::Takeover(int player)
{
  if (Dojo::Replay::p1_override || Dojo::Replay::p2_override || player > 1)
    return "Replay Already Taken Over";

  if (player < 0 || player > 1)
    return "Player Index Out of Bounds";

  std::ostringstream NoticeStream;

  if (player == 0)
    p1_override = true;
  else if (player == 1)
    p2_override = true;

  Dojo::training = true;

  NoticeStream << "Replay Takeover, Player " << player + 1 << " Override";
  return NoticeStream.str();
}

std::string Dojo::Replay::GetStatePath()
{
  std::string state_path = file_path.substr(0, file_path.find_last_of('.'));
  state_path.append(".st0");
  if (std::filesystem::exists(state_path))
    return state_path;
  return "";
}
