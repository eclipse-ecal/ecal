/* ========================= eCAL LICENSE =================================
 *
 * Copyright (C) 2016 - 2025 Continental Corporation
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

#pragma once

#include <cstdint>
#include <string>

namespace eCAL
{
  namespace eCALWriter
  {
    namespace UDP
    {
      struct SAttributes
      {
        std::string address;
        int         port{};
        int         ttl{};
        bool        broadcast{};
        bool        loopback{};
        int         send_buffer{};
        int         max_datagram_size{};

        std::string host_name;
        std::string topic_name;
        uint64_t    topic_id{};
      };
    }
  }
}