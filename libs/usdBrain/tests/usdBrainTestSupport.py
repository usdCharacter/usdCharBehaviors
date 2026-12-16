"""Shared by the usdBrain schema tests: locations, and plugin registration.

The tests run under ctest with PXR_PLUGINPATH_NAME pointing at the plugin's
resources directory. Run by hand without it, they register
libs/usdBrain/resources themselves. Either way registration happens here,
before any test touches the schema registry.
"""

import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
LIB_DIR = os.path.dirname(HERE)
REPO_DIR = os.path.dirname(os.path.dirname(LIB_DIR))
PYTHON_DIR = os.environ.get("USDBRAIN_PYTHON_DIR",
                            os.path.join(LIB_DIR, "python"))
EXAMPLES_DIR = os.environ.get("USDBRAIN_EXAMPLES_DIR",
                              os.path.join(REPO_DIR, "examples"))
RESOURCES_DIR = os.environ.get("USDBRAIN_RESOURCES_DIR",
                               os.path.join(LIB_DIR, "resources"))

if PYTHON_DIR not in sys.path:
    sys.path.insert(0, PYTHON_DIR)

from pxr import Plug  # noqa: E402


def RegisterPlugin():
    registry = Plug.Registry()
    plugin = registry.GetPluginWithName("usdBrain")
    if not plugin:
        registry.RegisterPlugins(RESOURCES_DIR)
        plugin = registry.GetPluginWithName("usdBrain")
    if not plugin:
        raise RuntimeError("cannot register the usdBrain plugin from "
                           + RESOURCES_DIR)
    return plugin


PLUGIN = RegisterPlugin()


def Example(*parts):
    return os.path.join(EXAMPLES_DIR, *parts)
