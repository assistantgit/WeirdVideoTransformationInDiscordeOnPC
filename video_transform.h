#pragma once

#include <algorithm>
#include <cmath>

namespace video_transform {

enum class Axis {
    Width,
    Height,
    Both
};

enum class HorizontalAnchor {
    Left,
    Center,
    Right
};

enum class VerticalAnchor {
    Top,
    Center,
    Bottom
};

enum class Interpolation {
    Linear,
    Smooth
};

struct Size {
    int width;
    int height;
};

inline int evenFloor(int value) {
    return std::max(2, value / 2 * 2);
}

inline int interpolateDimension(int from, int to, double progress, Interpolation interpolation) {
    from = evenFloor(from);
    to = evenFloor(to);
    progress = std::clamp(progress, 0.0, 1.0);
    if (interpolation == Interpolation::Smooth) {
        progress = progress * progress * (3.0 - 2.0 * progress);
    }
    const double value = from + (to - from) * progress;
    return std::max(2, static_cast<int>(std::lround(value / 2.0)) * 2);
}

inline Size interpolate(Size from, Size to, double progress,
                        Interpolation interpolation = Interpolation::Linear) {
    return {
        interpolateDimension(from.width, to.width, progress, interpolation),
        interpolateDimension(from.height, to.height, progress, interpolation)
    };
}

inline Size sizeAt(Size source, Size target, Axis axis, double progress,
                   Interpolation interpolation = Interpolation::Linear) {
    source = {evenFloor(source.width), evenFloor(source.height)};
    target = {
        std::clamp(evenFloor(target.width), 2, source.width),
        std::clamp(evenFloor(target.height), 2, source.height)
    };
    if (axis == Axis::Width || axis == Axis::Both) {
        source.width = interpolateDimension(source.width, target.width, progress, interpolation);
    }
    if (axis == Axis::Height || axis == Axis::Both) {
        source.height = interpolateDimension(source.height, target.height, progress, interpolation);
    }
    return source;
}

inline int cropOffset(int fullSize, int cropSize, HorizontalAnchor anchor) {
    if (anchor == HorizontalAnchor::Right) {
        return fullSize - cropSize;
    }
    if (anchor == HorizontalAnchor::Center) {
        return (fullSize - cropSize) / 4 * 2;
    }
    return 0;
}

inline int cropOffset(int fullSize, int cropSize, VerticalAnchor anchor) {
    if (anchor == VerticalAnchor::Bottom) {
        return fullSize - cropSize;
    }
    if (anchor == VerticalAnchor::Center) {
        return (fullSize - cropSize) / 4 * 2;
    }
    return 0;
}

}
