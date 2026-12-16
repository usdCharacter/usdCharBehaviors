// Writes the example brain's .brainexec to the path given, for the tests
// that load one from disk (the C99 driver of the C API).
#include "exampleBrain.h"

#include "brainBinary/binary.h"

#include <cstdio>
#include <string>
#include <vector>

int
main(int argc, char **argv)
{
    if (argc != 2) {
        std::printf("usage: brainE2EWriteExample <out.brainexec>\n");
        return 2;
    }
    const e2e::ExampleBrain example = e2e::BuildExampleBrain();
    const std::shared_ptr<const brain::Program> program =
        e2e::CompileDesc(example.desc);
    if (!program)
        return 1;
    std::string error;
    std::vector<uint8_t> bytes;
    if (!brain::WriteProgram(*program, &bytes, &error)) {
        std::printf("WriteProgram: %s\n", error.c_str());
        return 1;
    }
    std::FILE *file = std::fopen(argv[1], "wb");
    if (!file) {
        std::printf("cannot write %s\n", argv[1]);
        return 1;
    }
    const size_t written = std::fwrite(bytes.data(), 1, bytes.size(), file);
    if (std::fclose(file) != 0 || written != bytes.size()) {
        std::printf("short write to %s\n", argv[1]);
        return 1;
    }
    std::printf("wrote %zu bytes to %s\n", bytes.size(), argv[1]);
    return 0;
}
