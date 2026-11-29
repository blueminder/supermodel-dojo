#include "Dojo.h"
#include "OSD/FileSystemPath.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>

// record slots persistence: <InputRecordings dir>/<game>_<file>.rec
// format: per recorded slot, uint32 slot, uint32 frame count, then 22-byte frames
static std::string RecordSlotsPath()
{
  return FileSystemPath::GetPath(FileSystemPath::InputRecordings) + Dojo::game_name + '_' +
    std::to_string(Dojo::Training::record_file) + ".rec";
}

std::string Dojo::Training::LoadRecordSlotsFile()
{
  std::ifstream file(RecordSlotsPath(), std::ios::in | std::ios::binary);
  if (!file)
    return "Record Slots File Not Found";

  for (size_t i = 0; i < std::size(record_slot); i++)
    record_slot[i].clear();
  recorded_slots.clear();

  uint32_t slot = 0, count = 0;
  while (file.read((char*)&slot, sizeof(slot)) && file.read((char*)&count, sizeof(count)))
  {
    for (uint32_t i = 0; i < count; i++)
    {
      std::string frame(DOJO_FRAME_SIZE, '\0');
      if (!file.read(frame.data(), DOJO_FRAME_SIZE))
        break;
      record_slot[slot].push_back(frame);
    }
    recorded_slots.insert(slot);
  }

  std::ostringstream NoticeStream;
  NoticeStream << "Loaded Record Slots File " << record_file + 1;
  return NoticeStream.str();
}

std::string Dojo::Training::SaveRecordSlotsFile()
{
  std::ofstream file(RecordSlotsPath(), std::ios::out | std::ios::binary);
  for (int slot : recorded_slots)
  {
    uint32_t slot32 = slot, count = (uint32_t)record_slot[slot].size();
    file.write((char*)&slot32, sizeof(slot32));
    file.write((char*)&count, sizeof(count));
    for (const std::string& frame : record_slot[slot])
      file.write(frame.data(), DOJO_FRAME_SIZE);
  }

  std::ostringstream NoticeStream;
  NoticeStream << "Saved Record Slots File " << record_file + 1;
  return NoticeStream.str();
}

void Dojo::Training::TrainingFrameAction()
{
  if (//Frame::GetPlayer((uint8_t*)Dojo::current_frame.data()) == record_player &&
      recording)
    record_slot[current_record_slot].push_back(Dojo::current_frame);

  if (!recording && !playing_input &&
    playback_loop && trigger_playback[current_record_slot] &&
    Dojo::index > next_playback_frame)
  {
    PlayRecording(current_record_slot);
  }
}

std::string Dojo::Training::ToggleRecording(int slot)
{
  std::ostringstream NoticeStream;
  if (recording)
  {
    recording = false;
    NoticeStream << "Stop Recording Slot " << slot + 1 << " Player " << record_player + 1;
  }
  else
  {
    current_record_slot = slot;
    record_slot[slot].clear();
    recorded_slots.insert(slot);
    recording = true;
    NoticeStream << "Recording Slot " << slot + 1 << " Player " << record_player + 1;
  }
  return NoticeStream.str();
}

std::string Dojo::Training::TogglePlayback(int slot)
{
  std::ostringstream NoticeStream;
  if (playback_loop)
  {
    if (trigger_playback[slot])
    {
      trigger_playback[slot] = false;
      NoticeStream << "Stop Loop Slot " << slot + 1;
    }
    else
    {
      current_record_slot = slot;
      trigger_playback[slot] = true;
      NoticeStream << "Play Loop Slot " << slot + 1;
    }
  }
  else
  {
    current_record_slot = slot;
    NoticeStream << "Play Slot " << slot + 1;
    PlayRecording(slot);
  }
  return NoticeStream.str();
}

std::string Dojo::Training::ToggleRandomPlayback()
{
  if (recorded_slots.empty())
  {
    return "No Input Slots Recorded";
  }
  if (!playing_input)
  {
    auto it = recorded_slots.cbegin();
    srand((unsigned int)time(nullptr));
    int rnd = rand() % (int)recorded_slots.size();
    std::advance(it, rnd);
    current_record_slot = *it;
  }
  std::string notice = TogglePlayback(current_record_slot);
  return notice.substr(0, notice.size() - 2);
}

void Dojo::Training::PlayRecording(int slot)
{
  if (!recording && !playing_input)
  {
    playing_input = true;
    uint8_t to_add[DOJO_FRAME_SIZE] = { 0 };
    uint32_t target_frame = Dojo::index + 1 + Dojo::delay;
    for (std::string frame : record_slot[slot])
    {
      //to_add[0] = (uint8_t)record_player; // player
      memcpy(to_add, frame.data(), DOJO_FRAME_SIZE);
      to_add[1] = (uint8_t)Dojo::delay;  //delay
      memcpy(to_add + 2, (uint8_t*)&target_frame, 4); // frame number
      Dojo::AddLocalFrame((const char *)to_add);
      target_frame++;
    }
    next_playback_frame = target_frame;
    playing_input = false;
  }
}

std::string Dojo::Training::ToggleLoop()
{
  std::ostringstream NoticeStream;
  if (playback_loop)
  {
    playback_loop = false;
    NoticeStream << "Playback Loop Disabled.";
  }
  else
  {
    playback_loop = true;
    NoticeStream << "Playback Loop Enabled";
  }
  return NoticeStream.str();
}

std::string Dojo::Training::TogglePlayerSwap()
{
  record_player == 0 ?
    record_player = 1 :
    record_player = 0;

  Dojo::players_swapped = !Dojo::players_swapped;

  std::ostringstream NoticeStream;
  NoticeStream << "Controlling Player " << record_player + 1;
  return NoticeStream.str();
}

void Dojo::Training::ResetTraining()
{
  Dojo::players_swapped = false;

  record_player = 0;
  current_record_slot = 0;

  for (size_t i = 0; i < std::size(record_slot); i++)
  {
    record_slot[i].clear();
  }

  recorded_slots.clear();
}
