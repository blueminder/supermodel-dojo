#include "Dojo.h"

#include <chrono>

void Dojo::Transmitter::PushFrame(const std::string& frame)
{
  if (frame.size() != DOJO_FRAME_SIZE)
    return;

  {
    std::lock_guard<std::mutex> lock(transmission_mtx);
    transmission_frames.push_back(frame);
  }
  transmission_cv.notify_one();
}

void Dojo::Transmitter::TransmitterThread()
{
  if (SDLNet_Init() == -1)
  {
    printf("SDLNet_Init: %s\n", SDLNet_GetError());
    return;
  }

  IPaddress ip;
  if (SDLNet_ResolveHost(&ip, Dojo::spectator_ip.data(), Dojo::spectator_port) == -1)
  {
    printf("SDLNet_ResolveHost: %s\n", SDLNet_GetError());
    return;
  }

  TCPsocket socket = nullptr;
  while (!socket && !transmitter_ended)
  {
    socket = SDLNet_TCP_Open(&ip);
    if (!socket)
    {
      printf("SDLNet_TCP_Open: %s\n", SDLNet_GetError());
      SDL_Delay(100);
    }
  }
  if (!socket)
    return;

  std::vector<uint8_t> header_msg = Replay::BuildHeaderMessage(Dojo::game_name);
  std::vector<uint8_t> player_info_msg = Replay::BuildPlayerInfoMessage();

  if (SDLNet_TCP_Send(socket, header_msg.data(), (int)header_msg.size()) != (int)header_msg.size() ||
      SDLNet_TCP_Send(socket, player_info_msg.data(), (int)player_info_msg.size()) != (int)player_info_msg.size())
  {
    printf("SDLNet_TCP_Send: %s\n", SDLNet_GetError());
    SDLNet_TCP_Close(socket);
    return;
  }

  std::cout << "Transmission Started" << std::endl;

  Message::Writer frame_msg;
  frame_msg.AppendHeader(0, GAME_BUFFER);
  frame_msg.AppendInt(DOJO_FRAME_SIZE);

  uint32_t batch_count = 0;

  while (true)
  {
    std::string current_frame;

    {
      std::unique_lock<std::mutex> lock(transmission_mtx);
      transmission_cv.wait(lock, [] {
        return !transmission_frames.empty() || transmitter_ended;
      });
      if (transmission_frames.empty())
        break;
      current_frame = std::move(transmission_frames.front());
      transmission_frames.pop_front();
    }

    frame_msg.AppendContinuousData(current_frame.data(), DOJO_FRAME_SIZE);
    batch_count++;

    // send a packet per frame batch
    if (batch_count % FRAME_BATCH == 0)
    {
      std::vector<uint8_t> message = frame_msg.Msg();
      if (SDLNet_TCP_Send(socket, message.data(), (int)message.size()) != (int)message.size())
      {
        printf("SDLNet_TCP_Send: %s\n", SDLNet_GetError());
        SDLNet_TCP_Close(socket);
        return;
      }

      frame_msg = Message::Writer();
      frame_msg.AppendHeader(0, GAME_BUFFER);
      frame_msg.AppendInt(DOJO_FRAME_SIZE);
    }
  }

  // flush frames not yet sent
  if (batch_count % FRAME_BATCH != 0)
  {
    std::vector<uint8_t> message = frame_msg.Msg();
    if (SDLNet_TCP_Send(socket, message.data(), (int)message.size()) != (int)message.size())
      printf("SDLNet_TCP_Send: %s\n", SDLNet_GetError());
  }

  SDLNet_TCP_Close(socket);
  std::cout << "Transmission Ended" << std::endl;
}

void Dojo::Transmitter::Launch()
{
  if (!launched)
  {
    transmitter_thread = std::thread(&TransmitterThread);
    launched = true;
  }
}

void Dojo::Transmitter::End()
{
  transmitter_ended = true;
  {
    std::lock_guard<std::mutex> lock(transmission_mtx);
  }
  transmission_cv.notify_all();
  // wait for the queued frames to flush
  if (transmitter_thread.joinable())
    transmitter_thread.join();
}
