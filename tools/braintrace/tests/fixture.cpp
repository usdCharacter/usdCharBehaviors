// Writes the .brainexec files the braintrace command line tests run: the
// worked example of tests/exampleBrain.h, and a copy whose Land state is
// held longer (another program, for verify to tell apart).

#include "exampleBrain.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {

bool
Write(const std::string &path, const brain::Program &program)
{
    std::vector<uint8_t> bytes;
    std::string error;
    if (!brain::WriteProgram(program, &bytes, &error)) {
        std::fprintf(stderr, "WriteProgram: %s\n", error.c_str());
        return false;
    }
    std::FILE *file = std::fopen(path.c_str(), "wb");
    if (!file || std::fwrite(bytes.data(), 1, bytes.size(), file) != bytes.size()) {
        std::fprintf(stderr, "cannot write %s\n", path.c_str());
        if (file)
            std::fclose(file);
        return false;
    }
    return std::fclose(file) == 0;
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc != 2) {
        std::fprintf(stderr, "usage: braintraceFixture <dir>\n");
        return 2;
    }
    const std::string dir = argv[1];
    e2e::ExampleBrain example = e2e::BuildExampleBrain();
    const std::shared_ptr<const brain::Program> program = e2e::CompileDesc(example.desc);
    example.desc.transitions[example.toGround].blendTime = 0.5;
    const std::shared_ptr<const brain::Program> slower = e2e::CompileDesc(example.desc);
    if (!program || !slower)
        return 1;
    return Write(dir + "/example.brainexec", *program) &&
                   Write(dir + "/example_slow.brainexec", *slower)
               ? 0
               : 1;
}
