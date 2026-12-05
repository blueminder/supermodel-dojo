#include "SDLIncludes.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

namespace Dojo::Transmitter {
    void TransmitterThread();
    void Launch();
    void End();
    void PushFrame(const std::string& frame);

    inline std::deque<std::string> transmission_frames;
    inline std::mutex transmission_mtx;
    inline std::condition_variable transmission_cv;
    inline std::atomic<bool> transmitter_ended = false;
    inline bool launched = false;
    inline std::thread transmitter_thread;
}
