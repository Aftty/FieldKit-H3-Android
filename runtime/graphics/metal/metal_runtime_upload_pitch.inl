// Included inside machlator::gfx::metal. Metal pitches are in bytes; Vulkan's
// bufferRowLength and bufferImageHeight are in texels, including for BC and ASTC.
struct UploadPitch {
    uint64_t row_bytes, row_stride, slice_stride, span, packed;
    uint32_t rows, depth;

    static constexpr bool inside(uint32_t size, uint32_t mip, uint64_t start, uint64_t count) {
        if (!size || mip >= 32 || !count) return false;
        const uint32_t dim = size >> mip;
        const uint32_t limit = dim ? dim : 1;
        return start < limit && count <= limit - start;
    }

    bool plan(uint64_t width, uint64_t height, uint64_t slices, TextureBlock block_dim, uint32_t block_bytes,
              uint64_t bytes_per_row, uint64_t bytes_per_image) {
        if (!width || !height || !slices || width > UINT32_MAX || height > UINT32_MAX || slices > UINT32_MAX ||
            !block_dim.valid() || !block_bytes) return false;
        rows = static_cast<uint32_t>(block_dim.rows(height));
        depth = static_cast<uint32_t>(slices);
        row_bytes = block_dim.columns(width) * block_bytes;
        row_stride = bytes_per_row ? bytes_per_row : row_bytes;
        if (row_stride < row_bytes || row_stride > INT32_MAX) return false;
        // The last row need not have padding. A 2D upload does not step by bytesPerImage.
        const uint64_t last = (rows - 1) * row_stride + row_bytes;
        slice_stride = depth > 1 && bytes_per_image ? bytes_per_image : rows * row_stride;
        if (slice_stride < last || (depth > 1 && slice_stride > (UINT64_MAX - last) / (depth - 1))) return false;
        span = (depth - 1) * slice_stride + last;
        packed = row_bytes * rows * depth;  // <= span
        return true;
    }

    // replaceRegion: don't copy padding or require the driver to express arbitrary CPU strides.
    void stage(void* dst, const void* src) const {
        if (packed == span) {
            std::memcpy(dst, src, packed);
            return;
        }
        auto* out = static_cast<uint8_t*>(dst);
        const auto* in = static_cast<const uint8_t*>(src);
        for (uint32_t z = 0; z < depth; ++z) {
            for (uint32_t y = 0; y < rows; ++y) {
                std::memcpy(out, in + z * slice_stride + y * row_stride, row_bytes);
                out += row_bytes;
            }
        }
    }

    // Buffer blits must read the GPU buffer at execution time. Keep a single copy for the common case.
    template<class Region>
    bool describe(Region& r, uint64_t capacity, TextureBlock block_dim, uint32_t block_bytes, uint32_t alignment) const {
        if (!block_dim.valid() || !block_bytes || !alignment ||
            r.bufferOffset > capacity || span > capacity - r.bufferOffset || r.bufferOffset % alignment ||
            (rows > 1 && (row_stride % block_bytes || row_stride / block_bytes > UINT32_MAX / block_dim.width))) return false;
        r.bufferRowLength = rows > 1 ? static_cast<uint32_t>(row_stride / block_bytes * block_dim.width) : 0;
        r.bufferImageHeight = 0;
        if (depth > 1) {
            const uint64_t stride = rows > 1 ? row_stride : row_bytes;
            if (slice_stride % stride == 0 && slice_stride / stride <= UINT32_MAX / block_dim.height) {
                r.bufferImageHeight = static_cast<uint32_t>(slice_stride / stride * block_dim.height);
            } else if (slice_stride % alignment) {
                return false;  // cannot address each slice separately
            }
        }
        return true;
    }

    template<class Region, class Emit>
    void record(const Region& r, Emit emit) const {
        if (depth == 1 || r.bufferImageHeight) {
            emit(r);
            return;
        }
        // The Metal slice pitch is not an integral number of rows. Vulkan's default (0) would
        // silently read from the padding of the previous slice. Preserve the exact byte offsets.
        Region part = r;
        part.imageExtent.depth = 1;
        for (uint32_t z = 0; z < depth; ++z) {
            part.bufferOffset = r.bufferOffset + z * slice_stride;
            part.imageOffset.z = r.imageOffset.z + static_cast<int32_t>(z);
            emit(part);
        }
    }
};
