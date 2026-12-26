# Development

Layout: `android/` launcher and native glue, `runtime/` Win64
shim, `jit/` lazy recompilation, `gfx/` DXVK-based translation.

Builds run on GitHub Actions; push and watch the Actions tab.
For a local AOT pass you need your own game folder:

    ./build.sh --aot "/path/to/Devil May Cry 5"

Never commit game files, keys, or logs with personal paths.
