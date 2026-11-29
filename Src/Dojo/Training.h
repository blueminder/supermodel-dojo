namespace Dojo::Training {
  inline bool enabled = false;
  inline bool recording = false;
  inline std::vector<std::string> record_slot[3];
  inline std::set<int> recorded_slots;

  void TrainingFrameAction();

  std::string ToggleRecording(int slot);
  std::string TogglePlayback(int slot);
  std::string ToggleRandomPlayback();
  std::string ToggleLoop();
  std::string TogglePlayerSwap();
  std::string LoadRecordSlotsFile();
  std::string SaveRecordSlotsFile();

  void PlayRecording(int slot);
  void ResetTraining();

  inline bool playback_loop = false;
  inline bool playing_input = false;

  inline bool trigger_playback[3] = { false };
  inline uint32_t next_playback_frame = 0;

  inline int record_player = 0;
  inline int current_record_slot = 0;

  inline int record_file = 0; // record slots file index 0-9
} // namespace Dojo::Training
