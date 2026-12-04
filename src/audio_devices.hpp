#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace cv {

struct AudioDeviceInfo {
  uint32_t id = 0;
  std::string name;
  std::string nick;
  std::string description;
  std::string device_name;
  std::string product_name;
  std::string vendor_name;
  std::string audio_rate;
  std::string audio_channels;
  std::string audio_format;
  std::string media_class;
};

std::vector<AudioDeviceInfo> list_audio_devices();
std::string audio_device_display_name(const AudioDeviceInfo& device);
std::string audio_device_detail(const AudioDeviceInfo& device);
void print_audio_devices(const std::vector<AudioDeviceInfo>& devices);

inline std::vector<AudioDeviceInfo> filter_audio_devices(const std::vector<AudioDeviceInfo>& devices,
                                                         const std::string& media_class) {
  std::vector<AudioDeviceInfo> filtered;
  for (const auto& device : devices) {
    if (device.media_class == media_class) {
      filtered.push_back(device);
    }
  }
  return filtered;
}

inline std::string audio_device_label(const AudioDeviceInfo& device) {
  return std::to_string(device.id) + "  " + audio_device_display_name(device) + "  [" + audio_device_detail(device) +
         "]";
}

} // namespace cv
