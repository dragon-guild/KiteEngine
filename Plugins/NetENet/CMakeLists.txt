# Copyright 2026 Nguyen Phong (phong-nn) <nguyenphong0210pt@gmail.com>
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

if(COMMAND kite_add_plugin_module)
    if(WIN32)
        kite_add_plugin_module(NetENetRuntime runtime
            Runtime/src/NetENetPluginRuntime.cpp
            Runtime/src/ENetTransportBridge.cpp
            ThirdParty/enet/callbacks.c
            ThirdParty/enet/compress.c
            ThirdParty/enet/host.c
            ThirdParty/enet/list.c
            ThirdParty/enet/packet.c
            ThirdParty/enet/peer.c
            ThirdParty/enet/protocol.c
            ThirdParty/enet/win32.c
        )
    else()
        kite_add_plugin_module(NetENetRuntime runtime
            Runtime/src/NetENetPluginRuntime.cpp
            Runtime/src/ENetTransportBridge.cpp
            ThirdParty/enet/callbacks.c
            ThirdParty/enet/compress.c
            ThirdParty/enet/host.c
            ThirdParty/enet/list.c
            ThirdParty/enet/packet.c
            ThirdParty/enet/peer.c
            ThirdParty/enet/protocol.c
            ThirdParty/enet/unix.c
        )
    endif()
    if(TARGET NetENetRuntime)
        target_include_directories(NetENetRuntime PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/enet/include"
        )
    endif()
    return()
endif()
