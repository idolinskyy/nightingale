#pragma once

#include <cmath>
#include <cstdint>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace ngl::core {

struct PenSegment {
  double x1 = 0;
  double y1 = 0;
  double x2 = 0;
  double y2 = 0;
  std::uint32_t color = 0;
  double width = 2;

  [[nodiscard]] bool operator==(const PenSegment &) const = default;
};

class Drawing {
public:
  static constexpr double defaultWidth = 640;
  static constexpr double defaultHeight = 480;

  void setSize(double width, double height) {
    std::lock_guard<std::mutex> lock(mutex_);
    width_ = width;
    height_ = height;
    ++generation_;
  }

  [[nodiscard]] double width() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return width_;
  }

  [[nodiscard]] double height() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return height_;
  }

  void clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    segments_.clear();
    ++generation_;
  }

  static constexpr std::size_t maxSegments = 100'000;

  [[nodiscard]] bool add(PenSegment segment) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (segments_.size() >= maxSegments) {
      return false;
    }
    segments_.push_back(segment);
    ++generation_;
    return true;
  }

  [[nodiscard]] std::vector<PenSegment> segments() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return segments_;
  }

  [[nodiscard]] bool empty() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return segments_.empty();
  }

  [[nodiscard]] std::uint64_t generation() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return generation_;
  }

private:
  mutable std::mutex mutex_;
  std::vector<PenSegment> segments_;
  double width_ = defaultWidth;
  double height_ = defaultHeight;
  std::uint64_t generation_ = 0;
};

[[nodiscard]] inline std::string drawingCoordinate(double value) {
  const double rounded = std::round(value * 1000.0) / 1000.0;
  const auto whole = static_cast<long long>(std::round(rounded));
  if (std::abs(rounded - static_cast<double>(whole)) < 0.0005) {
    return std::to_string(whole);
  }
  std::ostringstream out;
  out.setf(std::ios::fixed);
  out.precision(3);
  out << rounded;
  return out.str();
}

[[nodiscard]] inline std::string drawingSvg(const std::vector<PenSegment> &segments,
                                            double width = Drawing::defaultWidth,
                                            double height = Drawing::defaultHeight) {
  if (segments.empty()) {
    return {};
  }
  const std::string canvasWidth = drawingCoordinate(width);
  const std::string canvasHeight = drawingCoordinate(height);
  std::string svg;
  svg += "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" + canvasWidth + "\" height=\"" +
         canvasHeight + "\" viewBox=\"0 0 " + canvasWidth + " " + canvasHeight + "\">\n";
  svg += "<rect width=\"" + canvasWidth + "\" height=\"" + canvasHeight + "\" fill=\"#ffffff\"/>\n";
  for (const PenSegment &segment : segments) {
    svg += "<line x1=\"" + drawingCoordinate(segment.x1) + "\" y1=\"" +
           drawingCoordinate(segment.y1) + "\" x2=\"" + drawingCoordinate(segment.x2) + "\" y2=\"" +
           drawingCoordinate(segment.y2) + "\" stroke=\"#";
    constexpr char digits[] = "0123456789abcdef";
    for (int shift = 20; shift >= 0; shift -= 4) {
      svg.push_back(digits[(segment.color >> static_cast<unsigned>(shift)) & 0xF]);
    }
    svg +=
      "\" stroke-width=\"" + drawingCoordinate(segment.width) + "\" stroke-linecap=\"round\"/>\n";
  }
  svg += "</svg>\n";
  return svg;
}

} // namespace ngl::core
