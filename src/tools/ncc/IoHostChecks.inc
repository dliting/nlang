/*---
    Compare a user-reviewed, immutable reference set with the selected files.
    This never loads native code or attests to a future deployment.
---*/
void MatchIoFile(const fs::path& file, const fs::path& reference)
{
    const auto error = "missing, shared or changed io host file: " + reference.filename().u8string();
    if (!fs::is_regular_file(file) || !fs::is_regular_file(reference) ||
        fs::equivalent(file, reference))
        throw std::runtime_error(error);
    auto remaining = fs::file_size(file);
    if (!remaining || remaining != fs::file_size(reference)) throw std::runtime_error(error);
    std::ifstream actual(file, std::ios::binary), approved(reference, std::ios::binary);
    char left[16384], right[16384];
    while (remaining) {
        const auto size = static_cast<std::streamsize>(std::min<std::uintmax_t>(remaining, sizeof left));
        if (!actual.read(left, size) || !approved.read(right, size) ||
            !std::equal(left, left + size, right))
            throw std::runtime_error(error);
        remaining -= size;
    }
}

void CheckIoHost(const Options& opts, const string& stdlib)
{
    if (opts.ioReference.empty()) return;
    const auto dir = fs::u8path(stdlib);
    if (dir.empty() || fs::exists(dir / "io.ncu"))
        throw std::runtime_error("expected standard io.npkg without a loose io.ncu");
    MatchIoFile(opts.runtime, opts.ioReference / "nvm");
    MatchIoFile(opts.ioNative, opts.ioReference / "nlang_io");
    MatchIoFile(dir / "io.n", opts.ioReference / "io.n");
    MatchIoFile(dir / "io.npkg", opts.ioReference / "io.npkg");
}
