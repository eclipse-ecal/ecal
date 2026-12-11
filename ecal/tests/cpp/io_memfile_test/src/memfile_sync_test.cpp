/* ========================= eCAL LICENSE =================================
 *
 * Copyright (C) 2016 - 2025 Continental Corporation
 * Copyright 2026 AUMOVIO and subsidiaries. All rights reserved.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 * ========================= eCAL LICENSE =================================
*/

#include "ecal_event.h"
#include "io/shm/ecal_memfile_db.h"
#include "io/shm/ecal_memfile_sync.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

namespace
{
  class CTestPayloadWriter : public eCAL::CPayloadWriter
  {
  public:
    explicit CTestPayloadWriter(size_t size_) : m_data(size_, 0x5A) {}

    bool WriteFull(void* buffer_, size_t size_) override
    {
      if (size_ > m_data.size()) return false;
      std::memcpy(buffer_, m_data.data(), size_);
      return true;
    }

    size_t GetSize() override
    {
      return m_data.size();
    }

  private:
    std::vector<uint8_t> m_data;
  };

  struct SScopedEventPair
  {
    eCAL::EventHandleT event_snd;
    eCAL::EventHandleT event_ack;

    SScopedEventPair(const std::string& memfile_name_, int32_t process_id_)
    {
      const std::string base = memfile_name_ + "_" + std::to_string(process_id_);
      eCAL::gOpenNamedEvent(&event_snd, base, false);
      eCAL::gOpenNamedEvent(&event_ack, base + "_ack", false);
    }

    ~SScopedEventPair()
    {
      eCAL::gCloseEvent(event_snd);
      eCAL::gCloseEvent(event_ack);
    }

    SScopedEventPair(const SScopedEventPair&) = delete;
    SScopedEventPair& operator=(const SScopedEventPair&) = delete;
  };

  eCAL::SSyncMemoryFileAttr DefaultAttr(int64_t timeout_ack_ms_ = 0)
  {
    eCAL::SSyncMemoryFileAttr attr{};
    attr.min_size        = 4096;
    attr.reserve         = 50;
    attr.timeout_open_ms = 200;
    attr.timeout_ack_ms  = timeout_ack_ms_;
    return attr;
  }
}

TEST(core_cpp_io, SyncMemoryFile_ConnectSyncAck)
{
  auto memfile_map = std::make_shared<eCAL::CMemFileMap>();
  eCAL::CSyncMemoryFile sync_file("ecal_sync_test_", 4096, DefaultAttr(1000), memfile_map);
  ASSERT_TRUE(sync_file.IsCreated());

  const int32_t pid1 = 41001;
  const int32_t pid2 = 41002;
  ASSERT_TRUE(sync_file.Connect(pid1));
  ASSERT_TRUE(sync_file.Connect(pid2));
  // Duplicate Connect should succeed without disrupting existing events
  ASSERT_TRUE(sync_file.Connect(pid1));

  SScopedEventPair sub1(sync_file.GetName(), pid1);
  SScopedEventPair sub2(sync_file.GetName(), pid2);

  std::atomic<int> received_count{0};
  auto run_sub = [&received_count](SScopedEventPair& sub) {
    if (eCAL::gWaitForEvent(sub.event_snd, 1000))
    {
      received_count.fetch_add(1, std::memory_order_relaxed);
      eCAL::gSetEvent(sub.event_ack);
    }
  };

  std::thread t1(run_sub, std::ref(sub1));
  std::thread t2(run_sub, std::ref(sub2));

  CTestPayloadWriter payload(64);
  eCAL::SWriterAttr wattr{};
  wattr.len                    = payload.GetSize();
  wattr.clock                  = 1;
  wattr.acknowledge_timeout_ms = 1000;

  const auto start = std::chrono::steady_clock::now();
  EXPECT_TRUE(sync_file.Write(payload, wattr));
  const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();

  t1.join();
  t2.join();

  EXPECT_EQ(received_count.load(), 2);
  EXPECT_LT(elapsed_ms, 500);
}

TEST(core_cpp_io, SyncMemoryFile_DisconnectUnblocksAndReconnectRestoresAck)
{
  auto memfile_map = std::make_shared<eCAL::CMemFileMap>();
  eCAL::CSyncMemoryFile sync_file("ecal_sync_disc_", 4096, DefaultAttr(2000), memfile_map);
  ASSERT_TRUE(sync_file.IsCreated());

  const int32_t pid = 42001;
  ASSERT_TRUE(sync_file.Connect(pid));
  SScopedEventPair sub(sync_file.GetName(), pid);

  CTestPayloadWriter payload(64);
  eCAL::SWriterAttr wattr{};
  wattr.len                    = payload.GetSize();
  wattr.clock                  = 1;
  wattr.acknowledge_timeout_ms = 2000;

  // Unblock an in-flight Write waiting for ack by calling Disconnect concurrently
  std::thread disconnector([&sync_file, &sub, pid]() {
    ASSERT_TRUE(eCAL::gWaitForEvent(sub.event_snd, 1000));
    EXPECT_TRUE(sync_file.Disconnect(pid));
  });

  const auto start_unblock = std::chrono::steady_clock::now();
  EXPECT_TRUE(sync_file.Write(payload, wattr));
  const auto unblock_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start_unblock).count();
  disconnector.join();
  EXPECT_LT(unblock_ms, 1000);

  // Subsequent Write must skip ack wait for the disconnected subscriber
  wattr.clock                  = 2;
  wattr.acknowledge_timeout_ms = 1000;
  const auto start_skip = std::chrono::steady_clock::now();
  EXPECT_TRUE(sync_file.Write(payload, wattr));
  const auto skip_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start_skip).count();
  EXPECT_LT(skip_ms, 500);

  // Calling Disconnect again on already-disconnected pid remains safe
  EXPECT_TRUE(sync_file.Disconnect(pid));

  // Reconnecting restores ack wait
  ASSERT_TRUE(sync_file.Connect(pid));
  // Drain any stale snd event from the skipped write
  while (eCAL::gWaitForEvent(sub.event_snd, 0)) {}

  // Verify Write actually blocks for the ACK timeout when no subscriber ACKs
  wattr.clock                  = 3;
  wattr.acknowledge_timeout_ms = 200;
  const auto start_wait = std::chrono::steady_clock::now();
  EXPECT_TRUE(sync_file.Write(payload, wattr));
  const auto wait_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start_wait).count();
  EXPECT_GE(wait_ms, 150);
  // Drain the snd event emitted by the unacknowledged write
  EXPECT_TRUE(eCAL::gWaitForEvent(sub.event_snd, 500));

  // Verify a subsequent ACK promptly unblocks Write
  std::atomic<bool> acked{false};
  std::thread reconnected_sub([&sub, &acked]() {
    if (eCAL::gWaitForEvent(sub.event_snd, 1000))
    {
      acked.store(true, std::memory_order_release);
      eCAL::gSetEvent(sub.event_ack);
    }
  });

  wattr.clock                  = 4;
  wattr.acknowledge_timeout_ms = 1000;
  const auto start_reconn = std::chrono::steady_clock::now();
  EXPECT_TRUE(sync_file.Write(payload, wattr));
  const auto reconn_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start_reconn).count();
  reconnected_sub.join();

  EXPECT_TRUE(acked.load(std::memory_order_acquire));
  EXPECT_LT(reconn_ms, 500);
}

TEST(core_cpp_io, SyncMemoryFile_ConcurrentWriteConnectDisconnect)
{
  auto memfile_map = std::make_shared<eCAL::CMemFileMap>();
  eCAL::CSyncMemoryFile sync_file("ecal_sync_conc_", 4096, DefaultAttr(0), memfile_map);
  ASSERT_TRUE(sync_file.IsCreated());

  constexpr int kNumPids = 8;
  constexpr int32_t kBasePid = 43000;
  std::atomic<bool> stop{false};

  std::thread mutator([&sync_file, &stop]() {
    int round = 0;
    while (!stop.load(std::memory_order_acquire))
    {
      const int32_t pid = kBasePid + (round % kNumPids);
      EXPECT_TRUE(sync_file.Connect(pid));
      // Repeated Connect exercises the steady-state no-op snapshot path
      EXPECT_TRUE(sync_file.Connect(pid));
      if ((round % 3) == 0)
      {
        EXPECT_TRUE(sync_file.Disconnect(pid));
      }
      ++round;
    }
  });

  CTestPayloadWriter payload(128);
  eCAL::SWriterAttr wattr{};
  wattr.len                    = payload.GetSize();
  wattr.acknowledge_timeout_ms = 0;

  for (int i = 0; i < 500; ++i)
  {
    wattr.clock = i;
    EXPECT_TRUE(sync_file.Write(payload, wattr));
  }

  stop.store(true, std::memory_order_release);
  mutator.join();
}

TEST(core_cpp_io, SyncMemoryFile_RecreatePreservesConnections)
{
  auto memfile_map = std::make_shared<eCAL::CMemFileMap>();
  eCAL::CSyncMemoryFile sync_file("ecal_sync_recreate_", 1024, DefaultAttr(0), memfile_map);
  ASSERT_TRUE(sync_file.IsCreated());

  const int32_t pid = 44001;
  ASSERT_TRUE(sync_file.Connect(pid));
  const std::string old_name = sync_file.GetName();

  // Trigger Recreate via CheckSize with a size larger than initial 4096 bytes
  EXPECT_TRUE(sync_file.CheckSize(16384));
  const std::string new_name = sync_file.GetName();
  EXPECT_NE(old_name, new_name);

  SScopedEventPair sub(new_name, pid);
  CTestPayloadWriter payload(16384);
  eCAL::SWriterAttr wattr{};
  wattr.len                    = payload.GetSize();
  wattr.clock                  = 1;
  wattr.acknowledge_timeout_ms = 0;

  EXPECT_TRUE(sync_file.Write(payload, wattr));
  EXPECT_TRUE(eCAL::gWaitForEvent(sub.event_snd, 500));
}
