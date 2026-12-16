// Writes the example brain's .brainexec to the first path given and the
// blend brain's (blendBrain.h: clips, inertializers, a hardware bridge) to
// the second, for the tests that load them from disk (the C99 driver of
// the C API).
#include "blendBrain.h"
#include "exampleBrain.h"

#include "brainBinary/binary.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {

bool
WriteTo(const brain::BrainDesc &desc, const char *path)
{
    const std::shared_ptr<const brain::Program> program = e2e::CompileDesc(desc);
    if (!program)
        return false;
    std::string error;
    std::vector<uint8_t> bytes;
    if (!brain::WriteProgram(*program, &bytes, &error)) {
        std::printf("WriteProgram: %s\n", error.c_str());
        return false;
    }
    std::FILE *file = std::fopen(path, "wb");
    if (!file) {
        std::printf("cannot write %s\n", path);
        return false;
    }
    const size_t written = std::fwrite(bytes.data(), 1, bytes.size(), file);
    if (std::fclose(file) != 0 || written != bytes.size()) {
        std::printf("short write to %s\n", path);
        return false;
    }
    std::printf("wrote %zu bytes to %s\n", bytes.size(), path);
    return true;
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc != 3) {
        std::printf("usage: brainE2EWriteExample <example.brainexec> "
                    "<blend.brainexec>\n");
        return 2;
    }
    if (!WriteTo(e2e::BuildExampleBrain().desc, argv[1]) ||
        !WriteTo(e2e::BuildBlendBrain().desc, argv[2]))
        return 1;
    return 0;
}
