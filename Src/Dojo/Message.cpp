#include "Dojo.h"
#include "Version.h"

uint32_t Dojo::Message::GetSize(const uint8_t* buffer)
{
  return *((uint32_t*)(&buffer[0]));
}

uint32_t Dojo::Message::GetSeq(const uint8_t* buffer) { return *((uint32_t*)(&buffer[4])); }
uint32_t Dojo::Message::GetCmd(const uint8_t* buffer) { return *((uint32_t*)(&buffer[8])); }

uint32_t Dojo::Message::ReadInt(const char* buffer, int* offset)
{
  uint32_t value;
  uint32_t len = sizeof(uint32_t);
  memcpy(&value, buffer + *offset, len);
  offset[0] += len;
  return value;
}

std::string Dojo::Message::ReadString(const char* buffer, int* offset)
{
  uint32_t len = ReadInt(buffer, offset);
  std::string out = std::string(buffer + *offset, len);
  offset[0] += len;
  // AppendString includes the trailing NUL; strip it so string compares work
  if (!out.empty() && out.back() == '\0')
    out.pop_back();
  return out;
}

std::string Dojo::Message::ReadContinuousData(const char* buffer, int* offset, uint32_t len)
{
  std::string out = std::string(buffer + *offset, len);
  offset[0] += len;
  return out;
}

std::vector<std::string> Dojo::Message::SplitString(const std::string& input, const char& delimiter)
{
  std::vector<std::string> sections;
  std::stringstream sstr(input);
  std::string section;

  while (getline(sstr, section, delimiter))
  {
      sections.push_back(section);
  }

  return sections;
}

std::vector<std::string> Dojo::Message::ReadPlayerInfo(const char* buffer, int* offset)
{
  std::string player_str = ReadString(buffer, offset);
  std::size_t sep = player_str.find_last_of('#');

  std::string player_name = player_str.substr(0, sep);
  std::string player_details = player_str.substr(sep + 1);

  auto player_info = SplitString(player_details, ',');
  player_info.push_back(player_name);
  std::rotate(player_info.rbegin(), player_info.rbegin() + 1, player_info.rend());

  return player_info;
}

Dojo::Message::Writer::Writer()
{
  size = 0;
};

void Dojo::Message::Writer::AppendHeader(uint32_t _sequence, uint32_t _command)
  {
    AppendInt(0);
    AppendInt(_sequence);
    AppendInt(_command);
  }

uint32_t Dojo::Message::Writer::UpdateSize()
{
  size = (uint32_t)(message.size() - DOJO_HEADER_LEN);
  message[0] = (uint8_t)(size & 0xFF);
  message[1] = (uint8_t)((size >> 8) & 0xFF);
  message[2] = (uint8_t)((size >> 16) & 0xFF);
  message[3] = (uint8_t)((size >> 24) & 0xFF);
  return size;
}

uint32_t Dojo::Message::Writer::GetSize() const
{
  return size;
}

void Dojo::Message::Writer::AppendInt(uint32_t value)
{
  message.push_back((uint8_t)(value & 0xFF));
  message.push_back((uint8_t)((value >> 8) & 0xFF));
  message.push_back((uint8_t)((value >> 16) & 0xFF));
  message.push_back((uint8_t)((value >> 24) & 0xFF));
}

void Dojo::Message::Writer::AppendString(const std::string& value)
{
  AppendInt((uint32_t)value.size() + 1);
  for (size_t i = 0; i < value.size() + 1; i++)
  {
    message.push_back((uint8_t)value[i]);
  }
}

void Dojo::Message::Writer::AppendData(const char* value, uint32_t size)
{
  AppendInt(size);
  for (uint32_t i = 0; i < size; i++)
  {
    message.push_back((uint8_t)value[i]);
  }
}

// append int by divisible data size after header before calling
void Dojo::Message::Writer::AppendContinuousData(const char* value, uint32_t size)
{
  for (uint32_t i = 0; i < size; i++)
  {
    message.push_back((uint8_t)value[i]);
  }
}

std::vector<uint8_t> Dojo::Message::Writer::Msg()
{
  UpdateSize();
  return message;
}

void Dojo::Message::ProcessBody(uint32_t cmd, uint32_t body_size, const char* buffer, int* offset)
{
  if (cmd == SPECTATE_START)
  {
    uint32_t v = ReadInt((const char*)buffer, offset);
    Dojo::Replay::header_version = v;
    std::string GameName = Message::ReadString((const char*)buffer, offset);
    std::string PlayerName = Message::ReadString((const char*)buffer, offset);
    std::string OpponentName = Message::ReadString((const char*)buffer, offset);
    std::string Quark = Message::ReadString((const char*)buffer, offset);
    std::string MatchCode = Message::ReadString((const char*)buffer, offset);

    Dojo::quark = Quark;
    Dojo::match_code = MatchCode;

    std::cout << "Game: " << GameName << std::endl;

    //if (!received_player_info)
    //{
      std::cout << "Player: " << PlayerName << std::endl;
      std::cout << "Opponent: " << OpponentName << std::endl;
    //}

    std::cout << "Quark: " << Quark << std::endl;
    std::cout << "Match Code: " << MatchCode << std::endl;

    //Net::Receiver::receiver_header_read = true;
  }
  else if (cmd == PLAYER_INFO)
  {
    auto p1_info = Message::ReadPlayerInfo(buffer, offset);
    auto p2_info = Message::ReadPlayerInfo(buffer, offset);

    auto& player_name = p1_info[0];
    auto& opponent_name = p2_info[0];

    //received_player_info = true;

    std::cout << "P1: " << player_name << std::endl;
    std::cout << "P2: " << opponent_name << std::endl;
  }
  else if (cmd == GAME_BUFFER)
  {
    uint32_t frame_size = Message::ReadInt((const char*)buffer, offset);

    // serial gun replays recorded before gun transport: axes are missing, reject
    if (frame_size < DOJO_FRAME_SIZE && Dojo::serial_gun_game)
    {
      if (!Dojo::replay_rejected)
        std::cout << "Replay Rejected: Recorded Before Serial Gun Support" << std::endl;
      Dojo::replay_rejected = true;
      return;
    }

    // read frames
    while (*offset < (int)body_size)
    {
      uint32_t len = frame_size;
      if (*offset + (int)len > (int)body_size)
        len = (uint32_t)((int)body_size - *offset);
      std::string frame = Message::ReadContinuousData((const char*)buffer, offset, len);

      if (frame.size() < DOJO_FRAME_SIZE)
        frame.resize(DOJO_FRAME_SIZE, 0);
      Dojo::AddNetFrame(frame.data());
    }
  }
  else if (cmd == GAME_END)
  {
    //Dojo::Session::disconnect_toggle = true;
  }
  else if (cmd == GAME_START)
  {
    uint32_t session_delay = Message::ReadInt((const char*)buffer, offset);
    Dojo::delay = session_delay;

    std::string host_version = Message::ReadString((const char*)buffer, offset);
    uint32_t host_ppc_frequency = Message::ReadInt((const char*)buffer, offset);
    std::string host_game_name = Message::ReadString((const char*)buffer, offset);
    std::string host_build_id = Message::ReadString((const char*)buffer, offset);

    // settings parity check: abort the session instead of desyncing later
    bool mismatch = false;
    if (host_version != SUPERMODEL_VERSION)
    {
      ErrorLog("netplay settings mismatch: version (host: %s, client: %s)\n", host_version.data(), SUPERMODEL_VERSION);
      mismatch = true;
    }
    if (host_ppc_frequency != Dojo::ppc_frequency)
    {
      ErrorLog("netplay settings mismatch: PowerPCFrequency (host: %u MHz, client: %u MHz)\n", host_ppc_frequency, Dojo::ppc_frequency);
      mismatch = true;
    }
    if (host_game_name != Dojo::game_name)
    {
      ErrorLog("netplay settings mismatch: game (host: %s, client: %s)\n", host_game_name.data(), Dojo::game_name.data());
      mismatch = true;
    }
    if (host_build_id != SUPERMODEL_BUILD_ID)
    {
      ErrorLog("netplay settings mismatch: build id (host: %s, client: %s)\n", host_build_id.data(), SUPERMODEL_BUILD_ID);
      mismatch = true;
    }

    if (mismatch)
    {
      Dojo::mismatch = true;
      return;
    }

    Dojo::FillDelay();

    // start every session from identical NVRAM state
    Dojo::clear_nvram = true;

    std::cout << "Starting Netplay Session, P" << Dojo::player + 1 << " D" << Dojo::delay << std::endl;
  }
}
