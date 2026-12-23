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

import pathlib
import sys

def main() -> int:
    src = pathlib.Path(sys.argv[1])
    dst = pathlib.Path(sys.argv[2])
    data = src.read_bytes()
    if dst.exists() and dst.stat().st_mtime >= src.stat().st_mtime:
        existing = dst.read_text(encoding="utf-8", errors="ignore")
        if f"/* byte_count={len(data)} */" in existing:
            return 0
    dst.parent.mkdir(parents=True, exist_ok=True)
    lines = [f"#pragma once", f"#include <cstdint>", f"/* byte_count={len(data)} */", "namespace Kite::Detail {"]
    lines.append(f"inline constexpr uint8_t kEmbeddedRobotoMediumTTF[{len(data)}] = {{")
    for off in range(0, len(data), 16):
        chunk = ", ".join(f"0x{b:02X}" for b in data[off:off + 16])
        comma = "," if (off + 16) < len(data) else ""
        lines.append(f"    {chunk}{comma}")
    lines.append("};")
    lines.append("}")
    dst.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
