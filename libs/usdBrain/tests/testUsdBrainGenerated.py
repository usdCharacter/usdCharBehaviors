"""The checked-in generated files are current.

Regenerates resources/plugInfo.json, resources/generatedSchema.usda and
resources/usdBrain/schema.usda from schema.usda into a scratch directory and
compares them with the checked-in files, and does the same for the schema
reference inside README.md. After editing schema.usda, run
libs/usdBrain/generate.sh and commit the result.

The comparison is exact, and usdGenSchema's output can change between
OpenUSD releases; the checked-in files are those of OpenUSD 26.11.
"""

import json
import os
import unittest

import usdBrainTestSupport as support
import usdBrainGenerate


class GeneratedTest(unittest.TestCase):

    def test_checked_in_files_are_current(self):
        problems = usdBrainGenerate.Check()
        self.assertEqual(problems, [],
                         "\n\n".join(problems) +
                         "\n\nrun libs/usdBrain/generate.sh")

    def test_plug_info_layout(self):
        """Codeless and relocatable: plugInfo.json names its own directory
        as both the plugin root and the resource path, and no library."""
        path = os.path.join(support.LIB_DIR, "resources", "plugInfo.json")
        with open(path, encoding="utf-8") as f:
            text = "".join(line for line in f if not line.startswith("#"))
        self.assertNotIn("@PLUG_INFO", text)
        plugins = json.loads(text)["Plugins"]
        self.assertEqual(len(plugins), 1)
        plugin = plugins[0]
        self.assertEqual(plugin["Name"], "usdBrain")
        self.assertEqual(plugin["Type"], "resource")
        self.assertEqual(plugin["Root"], ".")
        self.assertEqual(plugin["ResourcePath"], ".")
        self.assertEqual(plugin["LibraryPath"], "")

    def test_source_schema_copy_is_identical(self):
        with open(os.path.join(support.LIB_DIR, "schema.usda"), "rb") as f:
            source = f.read()
        with open(os.path.join(support.LIB_DIR, "resources", "usdBrain",
                               "schema.usda"), "rb") as f:
            self.assertEqual(f.read(), source)


if __name__ == "__main__":
    unittest.main(verbosity=2)
