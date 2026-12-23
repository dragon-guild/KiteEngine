// Copyright 2026 Nguyen Phong (phong-nn) <nguyenphong0210pt@gmail.com>
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#pragma once
#include <Kite/LocalShadowSettings.hpp>
#include <ostream>
#include <string>
#include <exception>

namespace Kite {
    inline void WriteLocalShadows(std::ostream& out,const LocalShadowSettings& s) {
        out << "      CastShadows: " << (s.CastShadows?"true":"false") << "\n";
        out << "      ShadowBias: " << s.Bias << "\n";
        out << "      ShadowSlopeBias: " << s.SlopeBias << "\n";
        out << "      ShadowNormalBias: " << s.NormalBias << "\n";
        out << "      ShadowFilterRadius: " << s.FilterRadius << "\n";
        out << "      ShadowNearPlane: " << s.NearPlane << "\n";
    }
    inline bool ReadLocalShadows(const std::string& text,LocalShadowSettings& s) {
        const auto colon=text.find(':');if(colon==std::string::npos)return false;
        const auto key=text.substr(0,colon);auto value=text.substr(colon+1);
        const auto first=value.find_first_not_of(" \t\r\n");
        value=first==std::string::npos?std::string{}:value.substr(first,value.find_last_not_of(" \t\r\n")-first+1);
        if(key=="CastShadows"){s.CastShadows=value=="true";return true;}
        float* target=key=="ShadowBias"?&s.Bias:key=="ShadowSlopeBias"?&s.SlopeBias:
            key=="ShadowNormalBias"?&s.NormalBias:key=="ShadowFilterRadius"?&s.FilterRadius:
            key=="ShadowNearPlane"?&s.NearPlane:nullptr;
        if(!target)return false;
        // Match the surrounding light fields: malformed text keeps defaults.
        try{*target=std::stof(value);}catch(const std::exception&){}
        return true;
    }

}
