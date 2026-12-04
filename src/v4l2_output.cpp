#include "v4l2_output.hpp"

#include "log.hpp"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <span>
#include <unistd.h>
#include <utility>

namespace cv {

namespace {

bool write_all(int fd, std::span<const std::byte> bytes) {
  const auto* data = reinterpret_cast<const uint8_t*>(bytes.data());
  size_t written = 0;
  while (written < bytes.size()) {
    const ssize_t result = ::write(fd, data + written, bytes.size() - written);
    if (result < 0) {
      if (errno == EINTR) {
        continue;
      }
      if (errno == EAGAIN || errno == EWOULDBLOCK) {
        return false;
      }
      throw AppError(errno_message("v4l2 output write failed"));
    }
    if (result == 0) {
      throw AppError("v4l2 output write returned 0 bytes");
    }
    written += static_cast<size_t>(result);
  }
  return true;
}

} // namespace

V4l2Output::V4l2Output(V4l2OutputConfig config) : config_(std::move(config)) {
  open_device();
  configure_format();
}

V4l2Output::~V4l2Output() {
  close_device();
}

void V4l2Output::send_bytes(std::span<const std::byte> bytes) {
  ++stats_.frames;
  if (!write_all(fd_.get(), bytes)) {
    ++stats_.dropped_writes;
    if (stats_.dropped_writes <= 3 || stats_.dropped_writes % 60 == 0) {
      log::warning("v4l2 output busy; dropped frame total_dropped=", stats_.dropped_writes);
    }
  }
}

void V4l2Output::write_frame(const RgbaFrame& frame) {
  if (frame.size.width != config_.size.width || frame.size.height != config_.size.height) {
    throw AppError("v4l2 output frame size changed");
  }
  if (config_.format == "mjpeg") {
    throw AppError("MJPEG v4l2 output requires MJPEG capture input");
  }
  if (config_.format == "rgba") {
    const size_t expected_rgba = static_cast<size_t>(frame.size.width) * frame.size.height * 4U;
    if (frame.pixels.size() < expected_rgba) {
      throw AppError("short RGBA frame");
    }
    send_bytes(std::span<const std::byte>(frame.pixels.data(), expected_rgba));
    return;
  }
  if (config_.format == "yuyv") {
    convert_rgba_to_yuyv(frame, buffer_);
  } else if (config_.format == "nv12") {
    convert_rgba_to_nv12(frame, buffer_);
  } else {
    throw AppError("unsupported v4l2 output format: " + config_.format);
  }
  send_bytes(buffer_);
}

void V4l2Output::write_frame(FrameView frame) {
  if (frame.size.width != config_.size.width || frame.size.height != config_.size.height) {
    throw AppError("v4l2 output frame size changed");
  }
  if (config_.format == "mjpeg") {
    if (frame.format != PixelFormat::Mjpeg) {
      throw AppError("MJPEG v4l2 output requires MJPEG capture input");
    }
    send_bytes(frame.bytes);
    return;
  }
  const bool matching_yuyv = config_.format == "yuyv" && frame.format == PixelFormat::Yuyv;
  const bool matching_nv12 = config_.format == "nv12" && frame.format == PixelFormat::Nv12;
  if (!matching_yuyv && !matching_nv12) {
    throw AppError("raw v4l2 output requires matching capture format or decoded frame");
  }
  const size_t stride = raw_frame_stride(frame);
  const size_t row_bytes = static_cast<size_t>(frame.size.width) * (matching_yuyv ? 2U : 1U);
  const size_t rows = static_cast<size_t>(frame.size.height) + (matching_yuyv ? 0U : frame.size.height / 2U);
  if (stride == row_bytes) {
    send_bytes(frame.bytes.first(row_bytes * rows));
    return;
  }
  buffer_.resize(row_bytes * rows);
  for (size_t row = 0; row < rows; ++row) {
    std::memcpy(buffer_.data() + row * row_bytes, frame.bytes.data() + row * stride, row_bytes);
  }
  send_bytes(buffer_);
}

void V4l2Output::open_device() {
  fd_.reset(::open(config_.device.c_str(), O_WRONLY | O_NONBLOCK | O_CLOEXEC));
  if (!fd_) {
    throw AppError(errno_message("open v4l2 output " + config_.device + " failed"));
  }

  v4l2_capability cap{};
  if (xioctl(fd_.get(), VIDIOC_QUERYCAP, &cap) != 0) {
    throw AppError(errno_message("VIDIOC_QUERYCAP output failed"));
  }
  const uint32_t caps = (cap.capabilities & V4L2_CAP_DEVICE_CAPS) != 0 ? cap.device_caps : cap.capabilities;
  if ((caps & V4L2_CAP_VIDEO_OUTPUT) == 0) {
    throw AppError(config_.device + " is not a single-plane V4L2 output device");
  }
  if ((caps & V4L2_CAP_READWRITE) == 0) {
    throw AppError(config_.device + " does not support write() output I/O");
  }
}

void V4l2Output::configure_format() {
  uint32_t fourcc = V4L2_PIX_FMT_YUYV;
  uint32_t bytes_per_pixel = 2;
  uint32_t sizeimage = config_.size.width * config_.size.height * 2;
  if (config_.format == "nv12") {
    fourcc = V4L2_PIX_FMT_NV12;
    bytes_per_pixel = 1;
    sizeimage = config_.size.width * config_.size.height * 3 / 2;
  } else if (config_.format == "rgba") {
    fourcc = V4L2_PIX_FMT_RGBA32;
    bytes_per_pixel = 4;
    sizeimage = config_.size.width * config_.size.height * 4;
  } else if (config_.format == "mjpeg") {
    fourcc = V4L2_PIX_FMT_MJPEG;
    bytes_per_pixel = 0;
    sizeimage = config_.size.width * config_.size.height * 2;
  } else if (config_.format != "yuyv") {
    throw AppError("video output format must be yuyv, nv12, rgba, or mjpeg");
  }

  v4l2_format fmt{};
  fmt.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
  fmt.fmt.pix.width = config_.size.width;
  fmt.fmt.pix.height = config_.size.height;
  fmt.fmt.pix.pixelformat = fourcc;
  fmt.fmt.pix.field = V4L2_FIELD_NONE;
  fmt.fmt.pix.bytesperline = config_.size.width * bytes_per_pixel;
  fmt.fmt.pix.sizeimage = sizeimage;

  if (xioctl(fd_.get(), VIDIOC_S_FMT, &fmt) != 0) {
    throw AppError(errno_message("VIDIOC_S_FMT output failed"));
  }
  if (fmt.fmt.pix.pixelformat != fourcc) {
    throw AppError("v4l2 output device did not accept " + config_.format);
  }
  if (fmt.fmt.pix.width != config_.size.width || fmt.fmt.pix.height != config_.size.height) {
    throw AppError("v4l2 output device changed requested size");
  }

  v4l2_streamparm parm{};
  parm.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
  parm.parm.output.timeperframe.numerator = 1;
  parm.parm.output.timeperframe.denominator = config_.fps;
  (void)xioctl(fd_.get(), VIDIOC_S_PARM, &parm);

  log::info("v4l2 output configured: ", config_.device,
            " ", config_.size.width, "x", config_.size.height,
            " ", config_.fps, "fps ", config_.format);
}

void V4l2Output::close_device() {
  fd_.reset();
}

} // namespace cv
