#pragma once

#include "common.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace cv {

struct FrameInterval {
  uint32_t numerator = 1;
  uint32_t denominator = 0;
};

struct FrameSizeInfo {
  Size size;
  std::vector<FrameInterval> intervals;
};

struct FormatInfo {
  uint32_t fourcc = 0;
  std::string description;
  std::vector<FrameSizeInfo> sizes;
};

struct VideoDeviceInfo {
  std::string path;
  std::string driver;
  std::string card;
  std::string bus;
  std::vector<FormatInfo> formats;
};

struct VideoModeCandidate {
  Size size;
  uint32_t fps = 0;
  PixelFormat format = PixelFormat::Unknown;
  int score = 0;
  std::string reason;
};

inline std::vector<VideoModeCandidate> rank_video_modes(const VideoDeviceInfo& device, bool include_fallback = false) {
  std::vector<VideoModeCandidate> modes;
  for (const auto& format : device.formats) {
    const PixelFormat pixel_format = pixel_format_from_v4l2(format.fourcc);
    if (pixel_format == PixelFormat::Unknown) {
      continue;
    }
    for (const auto& size : format.sizes) {
      if (size.intervals.empty()) {
        modes.push_back({size.size, 60, pixel_format, 0, {}});
        continue;
      }
      for (const auto& interval : size.intervals) {
        if (interval.numerator == 0) {
          continue;
        }
        modes.push_back({size.size, interval.denominator / interval.numerator, pixel_format, 0, {}});
      }
    }
  }
  if (modes.empty() && include_fallback) {
    modes.push_back({Size{1280, 720}, 60, PixelFormat::Auto, 0, "manual fallback"});
  }

  for (auto& mode : modes) {
    const bool mode_1080p = mode.size.width == 1920 && mode.size.height == 1080;
    const bool mode_720p = mode.size.width == 1280 && mode.size.height == 720;
    const bool mode_60 = mode.fps >= 60;
    const int format_score = mode.format == PixelFormat::Yuyv    ? 30
                             : mode.format == PixelFormat::Nv12  ? 25
                             : mode.format == PixelFormat::Mjpeg ? 20
                                                                 : 0;
    mode.score = (mode_1080p ? 10000 : 0) + (mode_720p ? 4000 : 0) + (mode_60 ? 3000 : 0) +
                 static_cast<int>(mode.size.width * mode.size.height / 1000) + static_cast<int>(mode.fps) * 10 +
                 format_score;
    if (mode.reason.empty()) {
      mode.reason = mode.format == PixelFormat::H264    ? "USB-friendly; encoder latency varies"
                    : mode.format == PixelFormat::Mjpeg ? "best practical USB bandwidth for 1080p60"
                                                        : "raw low decode latency";
    }
  }

  std::ranges::sort(modes, [](const VideoModeCandidate& a, const VideoModeCandidate& b) { return a.score > b.score; });
  modes.erase(std::unique(modes.begin(), modes.end(),
                          [](const VideoModeCandidate& a, const VideoModeCandidate& b) {
                            return a.size.width == b.size.width && a.size.height == b.size.height && a.fps == b.fps &&
                                   a.format == b.format;
                          }),
              modes.end());
  return modes;
}

std::vector<VideoDeviceInfo> list_video_devices();
void print_video_devices(const std::vector<VideoDeviceInfo>& devices);

} // namespace cv
