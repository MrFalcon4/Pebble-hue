#
# Build rules for Hue Lights (emery / Pebble Time 2 only for now).
#
#   pebble build                       release: PKJS pins the Hue plugin only
#   HUE_LIGHTS_SAMPLE=1 pebble build   emulator build: PKJS talks to the SAMPLE
#                                      fixture in tools/sample-plugin instead
#
import os

top = '.'
out = 'build'

HUE_PLUGIN_UUID = '6f9c1a44-3d1e-4b8a-9c2f-0d5e7a1b3c40'
SAMPLE_PLUGIN_UUID = '290994a5-b06a-417e-b75f-a80ed573a96b'

# Every C warning is an error. -Wno-unused-parameter because Pebble SDK
# callbacks hand us context pointers we often don't need. The SDK demotes a
# few checks back to warnings; re-promote the ones that matter.
STRICT_CFLAGS = ['-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                 '-Wshadow', '-Wformat=2', '-Wpointer-arith',
                 '-Werror=format-truncation', '-Werror=unused-function',
                 '-Werror=unused-variable', '-Werror=unused-value']


def options(ctx):
    ctx.load('pebble_sdk')


def configure(ctx):
    ctx.load('pebble_sdk')
    for platform in ctx.env.TARGET_PLATFORMS:
        ctx.all_envs[platform].append_value('CFLAGS', STRICT_CFLAGS)


def _write_target(ctx):
    """Generate build/js/hue_target.js; only rewritten when its content changes."""
    sample = os.environ.get('HUE_LIGHTS_SAMPLE') == '1'
    if sample:
        body = ("// GENERATED (HUE_LIGHTS_SAMPLE=1): EMULATOR BUILD, talks to the SAMPLE fixture.\n"
                "module.exports = { pluginUuid: '%s', sampleUuid: '%s' };\n"
                % (SAMPLE_PLUGIN_UUID, SAMPLE_PLUGIN_UUID))
    else:
        body = ("// GENERATED: release build, Philips Hue plugin by Pebble.\n"
                "module.exports = { pluginUuid: '%s', sampleUuid: null };\n" % HUE_PLUGIN_UUID)
    node = ctx.path.get_bld().make_node('js/hue_target.js')
    node.parent.mkdir()
    path = node.abspath()
    old = open(path).read() if os.path.exists(path) else None
    if old != body:
        with open(path, 'w') as f:
            f.write(body)
    return node


def build(ctx):
    ctx.load('pebble_sdk')

    binaries = []
    cached_env = ctx.env
    for platform in ctx.env.TARGET_PLATFORMS:
        ctx.env = ctx.all_envs[platform]
        ctx.set_group(ctx.env.PLATFORM_NAME)
        app_elf = '{}/pebble-app.elf'.format(ctx.env.BUILD_DIR)
        ctx.pbl_build(source=ctx.path.ant_glob('src/c/**/*.c'), target=app_elf, bin_type='app')
        binaries.append({'platform': platform, 'app_elf': app_elf})
    ctx.env = cached_env

    target_node = _write_target(ctx)
    ctx.set_group('bundle')
    ctx.pbl_bundle(binaries=binaries,
                   js=ctx.path.ant_glob(['src/pkjs/**/*.js']) + [target_node],
                   js_entry_file='src/pkjs/index.js')
