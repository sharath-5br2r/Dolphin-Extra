// Copyright 2019 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

class NetPlayChatUI
{
public:
  explicit NetPlayChatUI(std::function<void(const std::string&)> callback);
  ~NetPlayChatUI();

  using Color = std::array<float, 3>;

  void Display();
  void AppendChat(std::string message, Color color);
  void SendChatMessage();
  void Activate();
  void Collapse();
  void Expand();

  // Request a pillar snap on the next Display() call. Safe to call from any thread
  // (main thread / hotkey handler) — actual ImGui mutation is deferred to the video
  // thread inside Display().
  void RequestSnapLeftPillar() { m_pending_snap = PendingSnap::Left; }
  void RequestSnapRightPillar() { m_pending_snap = PendingSnap::Right; }

private:
  enum class PendingSnap
  {
    None,
    Left,
    Right,
  };

  char m_message_buf[256] = {};
  bool m_scroll_to_bottom = false;
  std::atomic<bool> m_activate{false};
  bool m_collapse = false;
  bool m_expand = false;
  bool m_is_scrolled_to_bottom = true;
  std::atomic<PendingSnap> m_pending_snap = PendingSnap::None;

  std::deque<std::pair<std::string, Color>> m_messages;
  std::mutex m_pending_mutex;
  std::deque<std::pair<std::string, Color>> m_pending_messages;
  std::function<void(const std::string&)> m_message_callback;
};

std::shared_ptr<NetPlayChatUI> GetNetPlayChatUI();
void SetNetPlayChatUI(std::shared_ptr<NetPlayChatUI> ui);
