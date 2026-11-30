#include <algorithm>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
void enableAnsi() {
  HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
  DWORD dwMode = 0;
  if (hOut != INVALID_HANDLE_VALUE && GetConsoleMode(hOut, &dwMode)) {
    SetConsoleMode(hOut, dwMode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
  }
}
#else
void enableAnsi() {}
#endif

volatile std::sig_atomic_t running = 1;
void handleSigint(int) { running = 0; }

struct SurfacePoint {
  float x, y, z;
  float nx, ny, nz;
  bool isSide;
};

struct Color {
  uint8_t r, g, b;
  bool operator!=(const Color &other) const {
    return r != other.r || g != other.g || b != other.b;
  }
};

struct Cell {
  char ch = ' ';
  Color col{0, 0, 0};
};

std::vector<std::string> glyphFor(char ch) {
  switch (ch) {
  case 'B':
    return {"####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."};
  case 'a':
    return {".....", ".....", ".###.", "....#", ".####", "#...#", ".####"};
  case 'h':
    return {"#....", "#....", "#.###", "##..#", "#...#", "#...#", "#...#"};
  case 'r':
    return {".....", ".....", "#.###", "##..#", "#....", "#....", "#...."};
  default:
    return std::vector<std::string>(7, ".....");
  }
}

uint8_t clampByte(float v) {
  // Clamp the float to [0, 255] BEFORE converting to int to avoid
  // undefined behavior on out-of-range or NaN inputs.
  float clamped = std::clamp(v, 0.0f, 255.0f);
  if (std::isnan(clamped)) {
    clamped = 0.0f;
  }
  int iv = static_cast<int>(clamped + 0.5f);
  return static_cast<uint8_t>(std::clamp(iv, 0, 255));
}

Color shadeHoloRed(float diffuse, float specular, float rim, float scanBoost,
                   float depthFade, bool isSide) {
  // High-contrast 3D shading with depth attenuation and neon-red rim highlights
  float sideContrast = isSide ? 0.85f : 1.0f;
  float base = std::clamp((0.08f + 0.92f * diffuse) * sideContrast, 0.0f, 1.0f);
  float hot = std::clamp(specular * 0.90f + rim * 0.45f + scanBoost * 0.55f,
                         0.0f, 1.0f);

  float r = (38.0f + 217.0f * std::pow(base, 0.78f) + 45.0f * hot) * depthFade;
  float g = (2.0f + 18.0f * base + 125.0f * std::pow(hot, 1.6f)) * depthFade;
  float b = (5.0f + 14.0f * base + 105.0f * std::pow(hot, 1.7f)) * depthFade;

  return {clampByte(r), clampByte(g), clampByte(b)};
}

void putHudText(std::vector<Cell> &frame, int screenW, int screenH, int row,
                int col, const std::string &text, Color c) {
  if (row < 0 || row >= screenH)
    return;
  for (size_t i = 0; i < text.size(); ++i) {
    int x = col + static_cast<int>(i);
    if (x >= 0 && x < screenW) {
      frame[row * screenW + x] = {text[i], c};
    }
  }
}

///////

void drawHudChrome(std::vector<Cell> &frame, int screenW, int screenH, int tick,
                   int yawDeg) {
  const Color frameCol{155, 16, 26};
  const Color accentCol{255, 48, 56};
  const Color brightCol{255, 130, 125};

  for (int c = 1; c < screenW - 1; ++c) {
    if (c < 4 || c > screenW - 5) {
      frame[c] = {'-', frameCol};
      frame[(screenH - 1) * screenW + c] = {'-', frameCol};
    }
  }
  frame[0] = {'+', accentCol};
  frame[screenW - 1] = {'+', accentCol};
  frame[(screenH - 1) * screenW] = {'+', accentCol};
  frame[screenH * screenW - 1] = {'+', accentCol};

  for (int r : {1, 2, screenH - 3, screenH - 2}) {
    frame[r * screenW] = {'|', frameCol};
    frame[r * screenW + (screenW - 1)] = {'|', frameCol};
  }

  putHudText(frame, screenW, screenH, 0, 2, "[ HOLO-CORE // BAHAR-3D ]",
             accentCol);

  char telemetry[40];
  std::snprintf(telemetry, sizeof(telemetry), "[ YAW:%03ddeg | SYNC:OK ]",
                yawDeg);
  putHudText(frame, screenW, screenH, 0,
             screenW - 2 - static_cast<int>(std::string(telemetry).size()),
             telemetry, accentCol);

  putHudText(frame, screenW, screenH, screenH - 1, 2,
             "[ CTRL+C : TERMINATE ]", frameCol);

  const int barWidth = 8;
  int active = (tick / 2) % (barWidth * 2);
  if (active >= barWidth)
    active = barWidth * 2 - 1 - active;
  std::string meter = "[ ";
  for (int i = 0; i < barWidth; ++i) {
    meter.push_back(i == active ? '#' : (std::abs(i - active) == 1 ? '=' : '-'));
  }
  meter += " ]";
  putHudText(frame, screenW, screenH, screenH - 1,
             screenW - 2 - static_cast<int>(meter.size()), meter,
             (tick % 16 < 8) ? brightCol : accentCol);
}

void drawFloorGrid(std::vector<Cell> &frame, std::vector<float> &zBuffer,
                   int screenW, int screenH, float cameraDist, float projX,
                   float projY, float scrollZ) {
  const float floorY = -1.28f;
  const float zNear = -1.6f;
  const float zFar = 5.5f;

  auto plotFloor = [&](float wx, float wz, char ch) {
    float invZ = 1.0f / (wz + cameraDist);
    int xp = static_cast<int>(screenW * 0.5f + projX * invZ * wx);
    int yp = static_cast<int>(screenH * 0.5f - projY * invZ * floorY);
    if (xp >= 1 && xp < screenW - 1 && yp >= 1 && yp < screenH - 1) {
      int idx = yp * screenW + xp;
      if (invZ > zBuffer[idx]) {
        zBuffer[idx] = invZ;
        float fade = std::clamp((zFar - wz) / (zFar - zNear), 0.15f, 1.0f);
        frame[idx].ch = ch;
        frame[idx].col = {clampByte(35.0f + 95.0f * fade),
                          clampByte(2.0f + 10.0f * fade),
                          clampByte(6.0f + 14.0f * fade)};
      }
    }
  };

  // Longitudinal perspective rails
  for (float wx = -5.4f; wx <= 5.45f; wx += 1.35f) {
    for (float wz = zNear; wz <= zFar; wz += 0.14f) {
      plotFloor(wx, wz, '.');
    }
  }

  // Moving horizontal depth crossbars
  const float spacing = 1.15f;
  float offset = std::fmod(scrollZ, spacing);
  for (float wz = zNear + offset; wz <= zFar; wz += spacing) {
    for (float wx = -5.4f; wx <= 5.4f; wx += 0.12f) {
      plotFloor(wx, wz, '-');
    }
  }
}

void drawOrbitalRing(std::vector<Cell> &frame, std::vector<float> &zBuffer,
                     int screenW, int screenH, float cameraDist, float projX,
                     float projY, float radiusX, float radiusZ, float tiltX,
                     float tiltZ, float phase, Color nodeCol, Color segCol) {
  const int steps = 240;
  const float twoPi = 6.28318530718f;
  float cosTx = std::cos(tiltX), sinTx = std::sin(tiltX);
  float cosTz = std::cos(tiltZ), sinTz = std::sin(tiltZ);

  for (int i = 0; i < steps; ++i) {
    if ((i % 20) >= 15)
      continue;

    float theta = twoPi * static_cast<float>(i) / steps + phase;
    float x0 = radiusX * std::cos(theta);
    float z0 = radiusZ * std::sin(theta);

    // Tilt around Z, then around X
    float x1 = x0 * cosTz;
    float y1 = x0 * sinTz;
    float y2 = y1 * cosTx - z0 * sinTx;
    float z2 = y1 * sinTx + z0 * cosTx;

    float invZ = 1.0f / (z2 + cameraDist);
    int xp = static_cast<int>(screenW * 0.5f + projX * invZ * x1);
    int yp = static_cast<int>(screenH * 0.5f - projY * invZ * y2);

    if (xp >= 1 && xp < screenW - 1 && yp >= 1 && yp < screenH - 1) {
      int idx = yp * screenW + xp;
      if (invZ > zBuffer[idx]) {
        zBuffer[idx] = invZ;
        bool isNode = (i % 60 == 0);
        float depthFade =
            std::clamp((radiusZ - z2) / (2.0f * radiusZ), 0.28f, 1.0f);
        if (isNode) {
          frame[idx].ch = '*';
          frame[idx].col = {clampByte(nodeCol.r * depthFade),
                            clampByte(nodeCol.g * depthFade),
                            clampByte(nodeCol.b * depthFade)};
        } else {
          frame[idx].ch = (z2 < 0.0f) ? '=' : '-';
          frame[idx].col = {clampByte(segCol.r * depthFade),
                            clampByte(segCol.g * depthFade),
                            clampByte(segCol.b * depthFade)};
        }
      }
    }
  }
}

void appendColorEscape(std::string &out, Color c) {
  char buf[24];
  int len = std::snprintf(buf, sizeof(buf), "\x1b[38;2;%u;%u;%um", c.r, c.g,
                          c.b);
  if (len > 0)
    out.append(buf, static_cast<size_t>(len));
}

int main() {
  enableAnsi();
  std::signal(SIGINT, handleSigint);

  const std::string word = "Bahar";
  const int glyphHeight = 7;
  const int letterSpacing = 1;

  // Assemble the 2D bitmap grid for the full word
  std::vector<std::string> grid(glyphHeight, "");
  for (size_t idx = 0; idx < word.size(); ++idx) {
    auto glyph = glyphFor(word[idx]);
    for (int r = 0; r < glyphHeight; ++r) {
      grid[r] += glyph[r];
      if (idx + 1 < word.size()) {
        grid[r] += std::string(letterSpacing, '.');
      }
    }
  }

  const int H = static_cast<int>(grid.size());
  const int W = static_cast<int>(grid[0].size());

  auto isFilled = [&](int r, int c) -> bool {
    if (r >= 0 && r < H && c >= 0 && c < W) {
      return grid[r][c] == '#';
    }
    return false;
  };

  // Extrude filled cells into a deep 3D surface point cloud with outward normals
  std::vector<SurfacePoint> points;
  const float scale = 0.21f;
  const float depth = 0.92f;
  const int subXY = 6;
  const int subZ = 12; // Dense sampling so ASCII characters stay tightly packed

  for (int r = 0; r < H; ++r) {
    for (int c = 0; c < W; ++c) {
      if (!isFilled(r, c))
        continue;

      float cx = (c - (W - 1) * 0.5f) * scale;
      float cy = ((H - 1) * 0.5f - r) * scale;

      // Front (-Z) and Back (+Z) faces
      for (int i = 0; i < subXY; ++i) {
        for (int j = 0; j < subXY; ++j) {
          float ox = ((i + 0.5f) / subXY - 0.5f) * scale;
          float oy = ((j + 0.5f) / subXY - 0.5f) * scale;
          points.push_back(
              {cx + ox, cy + oy, -depth * 0.5f, 0.0f, 0.0f, -1.0f, false});
          points.push_back(
              {cx + ox, cy + oy, depth * 0.5f, 0.0f, 0.0f, 1.0f, false});
        }
      }

      // Exposed side walls (skip shared internal faces)
      if (!isFilled(r, c - 1)) {
        for (int i = 0; i < subXY; ++i) {
          for (int k = 0; k < subZ; ++k) {
            float oy = ((i + 0.5f) / subXY - 0.5f) * scale;
            float oz = ((k + 0.5f) / subZ - 0.5f) * depth;
            points.push_back(
                {cx - scale * 0.5f, cy + oy, oz, -1.0f, 0.0f, 0.0f, true});
          }
        }
      }
      if (!isFilled(r, c + 1)) {
        for (int i = 0; i < subXY; ++i) {
          for (int k = 0; k < subZ; ++k) {
            float oy = ((i + 0.5f) / subXY - 0.5f) * scale;
            float oz = ((k + 0.5f) / subZ - 0.5f) * depth;
            points.push_back(
                {cx + scale * 0.5f, cy + oy, oz, 1.0f, 0.0f, 0.0f, true});
          }
        }
      }
      if (!isFilled(r - 1, c)) {
        for (int i = 0; i < subXY; ++i) {
          for (int k = 0; k < subZ; ++k) {
            float ox = ((i + 0.5f) / subXY - 0.5f) * scale;
            float oz = ((k + 0.5f) / subZ - 0.5f) * depth;
            points.push_back(
                {cx + ox, cy + scale * 0.5f, oz, 0.0f, 1.0f, 0.0f, true});
          }
        }
      }
      if (!isFilled(r + 1, c)) {
        for (int i = 0; i < subXY; ++i) {
          for (int k = 0; k < subZ; ++k) {
            float ox = ((i + 0.5f) / subXY - 0.5f) * scale;
            float oz = ((k + 0.5f) / subZ - 0.5f) * depth;
            points.push_back(
                {cx + ox, cy - scale * 0.5f, oz, 0.0f, -1.0f, 0.0f, true});
          }
        }
      }
    }
  }

  // Terminal viewport and lighting setup
  const int screenW = 86;
  const int screenH = 24;
  const std::string ramp = ":=+*#%@";

  // Angled top-right-front directional light to separate front & side faces
  float lx = 0.52f, ly = 0.58f, lz = -0.63f;
  float lLen = std::sqrt(lx * lx + ly * ly + lz * lz);
  lx /= lLen;
  ly /= lLen;
  lz /= lLen;

  // Half-vector for Blinn-Phong specular highlights (view dir is (0, 0, -1))
  float hx = lx, hy = ly, hz = lz - 1.0f;
  float hLen = std::sqrt(hx * hx + hy * hy + hz * hz);
  hx /= hLen;
  hy /= hLen;
  hz /= hLen;

  const float cameraDist = 4.9f;
  const float projX = 56.0f;
  const float projY =
      28.0f; // Compensates for ~2:1 terminal character height/width ratio

  float angleY = 0.0f;
  const float twoPi = 6.28318530718f;
  int tick = 0;

  std::cout << "\x1b[2J\x1b[?25l"; // Clear screen and hide cursor

  while (running) {
    std::vector<Cell> frame(screenW * screenH);
    std::vector<float> zBuffer(screenW * screenH, 0.0f);

    int yawDeg = static_cast<int>(std::fmod(angleY, twoPi) * 180.0f /
                                  3.14159265f) %
                 360;
    if (yawDeg < 0)
      yawDeg += 360;

    drawFloorGrid(frame, zBuffer, screenW, screenH, cameraDist, projX, projY,
                  tick * 0.05f);
    drawHudChrome(frame, screenW, screenH, tick, yawDeg);

    // Gentle dual-axis pitch wobble continuously reveals top/bottom 3D extrusions
    float tiltX = 0.24f + 0.16f * std::sin(angleY * 0.7f);
    float cosY = std::cos(angleY), sinY = std::sin(angleY);
    float cosX = std::cos(tiltX), sinX = std::sin(tiltX);

    // Sweeping horizontal laser scanline across the 3D word
    float scanX = std::sin(tick * 0.09f) * 3.4f;

    for (const auto &p : points) {
      // Rotate around Y-axis, then tilt around X-axis
      float x1 = p.x * cosY + p.z * sinY;
      float z1 = -p.x * sinY + p.z * cosY;
      float y2 = p.y * cosX - z1 * sinX;
      float z2 = p.y * sinX + z1 * cosX;

      // Rotate surface normal identically
      float nx1 = p.nx * cosY + p.nz * sinY;
      float nz1 = -p.nx * sinY + p.nz * cosY;
      float ny2 = p.ny * cosX - nz1 * sinX;
      float nz2 = p.ny * sinX + nz1 * cosX;

      float invZ = 1.0f / (z2 + cameraDist);
      int xp = static_cast<int>(screenW * 0.5f + projX * invZ * x1);
      int yp = static_cast<int>(screenH * 0.5f - projY * invZ * y2);

      if (xp >= 1 && xp < screenW - 1 && yp >= 1 && yp < screenH - 1) {
        int idx = yp * screenW + xp;
        if (invZ > zBuffer[idx]) {
          zBuffer[idx] = invZ;

          float diffuse = std::max(0.0f, nx1 * lx + ny2 * ly + nz2 * lz);
          float spec = std::pow(
              std::max(0.0f, nx1 * hx + ny2 * hy + nz2 * hz), 16.0f);
          float rim = std::pow(1.0f - std::abs(nz2), 2.0f);
          float scanDist = std::abs(p.x - scanX);
          float scanBoost = std::max(0.0f, 1.0f - scanDist * 2.2f);

          // Perspective depth fog: near points blaze bright, far points dim
          float depthFade = std::clamp((3.2f - z2) / 6.2f, 0.35f, 1.15f);

          float lum = std::clamp(
              (0.14f + 0.68f * diffuse + 0.45f * spec + 0.20f * scanBoost) *
                  depthFade,
              0.0f, 1.0f);
          int rampIdx = static_cast<int>(lum * (ramp.size() - 1));
          rampIdx = std::clamp(rampIdx, 0, static_cast<int>(ramp.size() - 1));

          frame[idx].ch = ramp[rampIdx];
          frame[idx].col =
              shadeHoloRed(diffuse, spec, rim, scanBoost, depthFade, p.isSide);
        }
      }
    }

    // Dual counter-rotating 3D gyroscopic rings weaving in front and behind
    drawOrbitalRing(frame, zBuffer, screenW, screenH, cameraDist, projX, projY,
                    3.45f, 1.55f, 0.32f, 0.16f, -angleY * 1.3f, {255, 160, 145},
                    {255, 45, 55});
    drawOrbitalRing(frame, zBuffer, screenW, screenH, cameraDist, projX, projY,
                    3.30f, 1.45f, -0.35f, -0.18f, angleY * 0.9f, {255, 130, 120},
                    {210, 24, 34});

    // Assemble ANSI TrueColor output in one string to eliminate flicker
    std::string output = "\x1b[H";
    output.reserve(screenW * screenH * 10);
    Color lastCol{0, 0, 0};
    bool hasColor = false;

    for (int r = 0; r < screenH; ++r) {
      for (int c = 0; c < screenW; ++c) {
        const Cell &cell = frame[r * screenW + c];
        if (cell.ch != ' ') {
          if (!hasColor || cell.col != lastCol) {
            appendColorEscape(output, cell.col);
            lastCol = cell.col;
            hasColor = true;
          }
        }
        output.push_back(cell.ch);
      }
      output.push_back('\n');
    }
    output += "\x1b[0m";

    std::cout << output << std::flush;

    angleY += 0.06f;
    ++tick;
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
  }

  std::cout << "\x1b[?25h\x1b[0m\n"; // Restore cursor and color on exit
  return 0;
}
