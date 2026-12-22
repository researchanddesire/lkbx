#ifndef RAD_FRAME_BUFFER_H
#define RAD_FRAME_BUFFER_H
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

// Two RGB565 pictures in memory in front of a display that is slow to write:
// the one the pages draw into, and a copy of what the panel already shows.
// Drawing only writes memory. nextSlice() then compares the rows that were
// drawn on and hands out the parts that differ, so clearing an area and
// drawing it again costs the panel only what really changed, and nothing
// half drawn is sent as long as a drawing step holds the caller's lock.
//
// It knows nothing about the display, the lock or the allocator:
//   * the caller gives one block of memoryBytes(width, height) bytes, aligned
//     for uint16_t. It is only read and written by the CPU, so PSRAM is fine;
//   * every call needs the caller's display lock, nextSlice() too, but the
//     pixels a slice points at stay unchanged until the next call of
//     nextSlice(). One task calls it and may send them without the lock.
//
// Plain C++17 without Arduino, tested on the host (test_frame_buffer).
class FrameBuffer {
  public:
    // One rectangle for the panel. Row n starts at pixels + n * stride.
    struct Slice {
        int16_t x = 0;
        int16_t y = 0;
        int16_t w = 0;
        int16_t h = 0;
        const uint16_t *pixels = nullptr;
        int16_t stride = 0;
    };

    enum class Next {
        Send,  // `slice` holds a rectangle to send
        More,  // compared its share of rows and found nothing yet; call again
        Done,  // reached the bottom; the next call starts at the top
    };

    // Opening another window on the panel costs about as much time as this
    // many pixels. Unchanged pixels up to this many are sent along instead.
    static constexpr int kWindowCost = 32;
    // Rows compared per call. The lock is held that long, and both copies of
    // these rows still fit the data cache (32 KB) when the slice is sent: with
    // 48 rows a full 320 x 240 picture was read from PSRAM three times over.
    static constexpr int kRowsPerCall = 8;

    static constexpr size_t memoryBytes(int width, int height) {
        return 2 * pixelBytes(width, height) +
               static_cast<size_t>(height) * sizeof(Row);
    }

    // The panel is taken to show anything at all: the first pass sends every
    // pixel. False when the arguments cannot be used.
    bool begin(void *memory, int width, int height) {
        if (memory == nullptr || width <= 0 || height <= 0) return false;
        width_ = width;
        height_ = height;
        picture_ = static_cast<uint16_t *>(memory);
        sent_ = picture_ + static_cast<size_t>(width) * height;
        rows_ = reinterpret_cast<Row *>(sent_ +
                                        static_cast<size_t>(width) * height);
        cursor_ = 0;
        memset(memory, 0, memoryBytes(width, height));
        invalidate();
        return true;
    }

    bool ready() const { return picture_ != nullptr; }
    int width() const { return width_; }
    int height() const { return height_; }
    // What the panel shows once the last slice is sent.
    const uint16_t *sentPicture() const { return sent_; }
    // Goes up with every drawing call that touched the picture.
    uint32_t drawCount() const { return drawCount_; }

    // Forgets what the panel shows (after its power or memory was lost).
    void invalidate() {
        if (!ready()) return;
        for (int y = 0; y < height_; ++y) rows_[y].unknown = 1;
        ++drawCount_;
    }

    // The caller sent this area of the picture to the panel itself.
    void assumeShown(int x, int y, int w, int h) {
        const int left = x < 0 ? 0 : x;
        const int right = x + w > width_ ? width_ : x + w;
        const int top = y < 0 ? 0 : y;
        const int bottom = y + h > height_ ? height_ : y + h;
        if (left >= right || top >= bottom) return;
        for (int row = top; row < bottom; ++row) {
            const size_t offset = static_cast<size_t>(row) * width_ + left;
            memcpy(sent_ + offset, picture_ + offset,
                   static_cast<size_t>(right - left) * sizeof(uint16_t));
            if (left == 0 && right == width_) rows_[row].unknown = 0;
        }
    }

    void pixel(int x, int y, uint16_t color) {
        if (x < 0 || y < 0 || x >= width_ || y >= height_) return;
        picture_[static_cast<size_t>(y) * width_ + x] = color;
        mark(y, x, x + 1);
        ++drawCount_;
    }

    // A negative width or height extends to the left or upwards, with (x, y)
    // still inside, as in Adafruit GFX.
    void fill(int x, int y, int w, int h, uint16_t color) {
        if (w < 0) {
            x += w + 1;
            w = -w;
        }
        if (h < 0) {
            y += h + 1;
            h = -h;
        }
        const int left = x < 0 ? 0 : x;
        const int right = x + w > width_ ? width_ : x + w;
        const int top = y < 0 ? 0 : y;
        const int bottom = y + h > height_ ? height_ : y + h;
        if (left >= right || top >= bottom) return;
        const uint16_t *first =
            picture_ + static_cast<size_t>(top) * width_ + left;
        for (int col = left; col < right; ++col) {
            picture_[static_cast<size_t>(top) * width_ + col] = color;
        }
        mark(top, left, right);
        for (int row = top + 1; row < bottom; ++row) {
            memcpy(picture_ + static_cast<size_t>(row) * width_ + left, first,
                   static_cast<size_t>(right - left) * sizeof(uint16_t));
            mark(row, left, right);
        }
        ++drawCount_;
    }

    void blit(int x, int y, const uint16_t *source, int w, int h) {
        const int left = x < 0 ? 0 : x;
        const int right = x + w > width_ ? width_ : x + w;
        const int top = y < 0 ? 0 : y;
        const int bottom = y + h > height_ ? height_ : y + h;
        if (source == nullptr || left >= right || top >= bottom) return;
        for (int row = top; row < bottom; ++row) {
            memcpy(picture_ + static_cast<size_t>(row) * width_ + left,
                   source + static_cast<size_t>(row - y) * w + (left - x),
                   static_cast<size_t>(right - left) * sizeof(uint16_t));
            mark(row, left, right);
        }
        ++drawCount_;
    }

    // The next part of the picture the panel does not show yet, from the top
    // down. The slice counts as sent from here on.
    Next nextSlice(Slice &slice) {
        if (!ready()) return Next::Done;
        for (int budget = kRowsPerCall; budget > 0; --budget) {
            if (cursor_ >= height_) {
                cursor_ = 0;
                return Next::Done;
            }
            int from, to;
            if (!firstRun(cursor_, from, to)) {
                ++cursor_;
                continue;
            }
            takeSlice(from, to, budget, slice);
            return Next::Send;
        }
        return Next::More;
    }

  private:
    struct Row {
        // Columns [from, to) were drawn on since the row was last compared.
        int16_t from;
        int16_t to;
        // What the panel shows here is not known: send the whole row.
        int16_t unknown;
    };
    static_assert(alignof(Row) <= alignof(uint16_t),
                  "the rows follow the pictures in one block");

    static constexpr size_t pixelBytes(int width, int height) {
        return static_cast<size_t>(width) * height * sizeof(uint16_t);
    }

    void mark(int y, int from, int to) {
        Row &row = rows_[y];
        if (row.from >= row.to) {
            row.from = static_cast<int16_t>(from);
            row.to = static_cast<int16_t>(to);
            return;
        }
        if (from < row.from) row.from = static_cast<int16_t>(from);
        if (to > row.to) row.to = static_cast<int16_t>(to);
    }

    static bool aligned(const uint16_t *pixel) {
        return (reinterpret_cast<uintptr_t>(pixel) & 3) == 0;
    }
    static uint32_t pairAt(const uint16_t *pixel) {
        uint32_t pair;
        memcpy(&pair, __builtin_assume_aligned(pixel, 4), sizeof(pair));
        return pair;
    }

    // The first column in [x, end) where two rows differ, or end. Compares
    // two pixels at a time where it can.
    static int firstDifference(const uint16_t *a, const uint16_t *b, int x,
                               int end) {
        if (x < end && !aligned(a + x)) {
            if (a[x] != b[x]) return x;
            ++x;
        }
        if (aligned(a + x) && aligned(b + x)) {
            while (x + 2 <= end && pairAt(a + x) == pairAt(b + x)) x += 2;
        }
        while (x < end && a[x] == b[x]) ++x;
        return x;
    }

    // The leftmost run of changed pixels in a row. Short unchanged gaps are
    // part of a run. Drops from the row's span what turned out unchanged.
    bool firstRun(int y, int &from, int &to) {
        Row &row = rows_[y];
        if (row.unknown) {
            from = 0;
            to = width_;
            return true;
        }
        const size_t offset = static_cast<size_t>(y) * width_;
        const uint16_t *drawn = picture_ + offset;
        const uint16_t *shown = sent_ + offset;
        const int x = firstDifference(drawn, shown, row.from, row.to);
        if (x >= row.to) {
            row.from = row.to = 0;
            return false;
        }
        row.from = static_cast<int16_t>(x);
        from = to = x;
        for (int next = x; next < row.to && next - to < kWindowCost;) {
            to = next + 1;
            while (to < row.to && drawn[to] != shown[to]) ++to;
            const int reach = to + kWindowCost;
            next = firstDifference(drawn, shown, to,
                                   reach < row.to ? reach : row.to);
        }
        return true;
    }

    // Grows the run at the cursor downwards while sending one larger
    // rectangle is cheaper than opening another window, and marks it sent.
    void takeSlice(int from, int to, int budget, Slice &slice) {
        const int top = cursor_;
        int bottom = top + 1;
        for (; bottom < height_ && bottom - top < budget; ++bottom) {
            int nextFrom, nextTo;
            if (!firstRun(bottom, nextFrom, nextTo)) break;
            const int left = nextFrom < from ? nextFrom : from;
            const int right = nextTo > to ? nextTo : to;
            const int rows = bottom - top;
            const int extra = (right - left) * (rows + 1) -
                              (to - from) * rows - (nextTo - nextFrom);
            if (extra > kWindowCost) break;
            from = left;
            to = right;
        }
        for (int y = top; y < bottom; ++y) {
            const size_t offset = static_cast<size_t>(y) * width_ + from;
            memcpy(sent_ + offset, picture_ + offset,
                   static_cast<size_t>(to - from) * sizeof(uint16_t));
            // Everything left of the run is known to be unchanged, and a row
            // that was unknown is sent from edge to edge.
            Row &row = rows_[y];
            row.unknown = 0;
            if (to >= row.to) {
                row.from = row.to = 0;
            } else {
                row.from = static_cast<int16_t>(to);
            }
        }
        slice.x = static_cast<int16_t>(from);
        slice.y = static_cast<int16_t>(top);
        slice.w = static_cast<int16_t>(to - from);
        slice.h = static_cast<int16_t>(bottom - top);
        slice.pixels = sent_ + static_cast<size_t>(top) * width_ + from;
        slice.stride = static_cast<int16_t>(width_);
    }

    uint16_t *picture_ = nullptr;
    uint16_t *sent_ = nullptr;
    Row *rows_ = nullptr;
    int width_ = 0;
    int height_ = 0;
    int cursor_ = 0;
    uint32_t drawCount_ = 0;
};

#endif  // RAD_FRAME_BUFFER_H
