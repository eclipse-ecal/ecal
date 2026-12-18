/* ========================= eCAL LICENSE =================================
 *
 * Copyright (C) 2016 - 2019 Continental Corporation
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

/**
 * @brief  eCAL common memory file broadcast
**/

#pragma once

#include <chrono>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "relocatable_circular_queue.h"
#include "io/shm/ecal_memfile.h"
#include "config/attributes/registration_shm_attributes.h"
#include <util/entity_id_generator.h>
#include <ecal/ecal.h>

namespace eCAL 
{
  static inline std::int64_t CreateTimestamp()
  {
    const auto time_point = std::chrono::steady_clock::now();
    return static_cast<std::int64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(time_point.time_since_epoch()).count());
  }

  static inline std::uint64_t CreateEventId()
  {
    // TODO: For MacOS, we will need another method to ensure the max file name length (31 chars) is not exceeded. 
    // For now, we will use the entity id generator to create a unique ID
    return static_cast<std::uint64_t>(Util::GenerateUniqueEntityId());
  }

  static inline std::string BuildPayloadMemfileName(const std::string& name, std::uint64_t memfile_id)
  {
    return name + "_" + std::to_string(memfile_id);
  }

  enum class eMemfileBroadcastEventType : std::int32_t
  {
    INVALID,
    EVENT_CREATED,
    EVENT_REMOVED,
    EVENT_UPDATED,
    //EVENT_HEARTBEAT
  };

#pragma pack(push, 1)
  struct SMemfileBroadcastEvent
  {
    std::int32_t process_id{};
    std::int64_t timestamp{};
    std::uint64_t event_id{};
    eMemfileBroadcastEventType type{};
  };
#pragma pack(pop)

  using MemfileBroadcastEventListT = std::vector<const SMemfileBroadcastEvent *>;

  class CMemoryFileBroadcast
  {
  public:
    CMemoryFileBroadcast(std::shared_ptr<CMemFileMap> memfile_map_);

    bool Create(const Registration::SHM::SAttributes& attr_);
    bool Destroy();

    std::string GetName() const;

    bool FlushLocalEventQueue();
    bool FlushGlobalEventQueue();

    bool SendEvent(std::uint64_t event_id, eMemfileBroadcastEventType type);
    bool ReceiveEvents(MemfileBroadcastEventListT& event_list, std::int64_t timeout, bool enable_loopback = false);

  private:
    bool IsMemfileVersionCompatible(const void * memfile_address) const;
    void ResetMemfile(void * memfile_address);

    bool m_created;
    Registration::SHM::SAttributes m_attributes;
    std::unique_ptr<CMemoryFile> m_broadcast_memfile;
    std::vector<char> m_broadcast_memfile_local_buffer;

    RelocatableCircularQueue<SMemfileBroadcastEvent> m_event_queue;

    std::int64_t m_last_timestamp;
  };
}