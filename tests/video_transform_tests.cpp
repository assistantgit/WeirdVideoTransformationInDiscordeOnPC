#include "video_transform.h"

#include <iostream>

static bool expectSize(video_transform::Size actual, int width, int height, const char* name) {
    if (actual.width == width && actual.height == height) {
        return true;
    }
    std::cerr << name << ": expected " << width << "x" << height
              << ", got " << actual.width << "x" << actual.height << "\n";
    return false;
}

int main() {
    using namespace video_transform;
    const Size source{320, 240};
    const Size minimum{160, 120};

    if (!expectSize(sizeAt(source, minimum, Axis::Height, 0.0), 320, 240, "height start") ||
        !expectSize(sizeAt(source, minimum, Axis::Height, 0.5), 320, 180, "height midpoint") ||
        !expectSize(sizeAt(source, minimum, Axis::Height, 1.0), 320, 120, "height end") ||
        !expectSize(sizeAt(source, minimum, Axis::Width, 0.5), 240, 240, "width midpoint") ||
        !expectSize(sizeAt(source, minimum, Axis::Both, 0.5), 240, 180, "both midpoint")) {
        return 1;
    }

    if (!expectSize(interpolate(source, minimum, 0.25), 280, 210, "linear keyframe") ||
        !expectSize(interpolate(source, minimum, 0.25, Interpolation::Smooth), 296, 222,
                    "smooth keyframe") ||
        !expectSize(interpolate(minimum, source, 0.5), 240, 180, "growing keyframe")) {
        return 1;
    }

    if (cropOffset(320, 160, HorizontalAnchor::Left) != 0 ||
        cropOffset(320, 160, HorizontalAnchor::Center) != 80 ||
        cropOffset(320, 160, HorizontalAnchor::Right) != 160 ||
        cropOffset(240, 120, VerticalAnchor::Top) != 0 ||
        cropOffset(240, 120, VerticalAnchor::Center) != 60 ||
        cropOffset(240, 120, VerticalAnchor::Bottom) != 120) {
        std::cerr << "Crop anchors returned unexpected offsets.\n";
        return 1;
    }

    if (!expectSize(sizeAt({319, 239}, {161, 121}, Axis::Both, 1.0), 160, 120, "even end")) {
        return 1;
    }
    return 0;
}
