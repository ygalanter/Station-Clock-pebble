import json
import os.path
import zipfile

top = '.'
out = 'build'

# The phone app only applies `usesPermissions` (and grants plugin access) to a
# pbw marked manifestVersion 2; the stock SDK bundle step doesn't set it. Same
# as the mobile app's scripts/pack-plugin-pbw.py does for watchapp projects.
def mark_permissions(ctx):
    for pbw in ctx.path.get_bld().ant_glob('*.pbw'):
        path = pbw.abspath()
        with zipfile.ZipFile(path) as z:
            appinfo = json.loads(z.read('appinfo.json'))
            if appinfo.get('manifestVersion') == 2:
                continue
            entries = [(i, z.read(i)) for i in z.infolist()
                       if i.filename != 'appinfo.json']
        appinfo['manifestVersion'] = 2
        with zipfile.ZipFile(path, 'w', zipfile.ZIP_DEFLATED) as z:
            z.writestr('appinfo.json', json.dumps(appinfo, indent=2))
            for info, data in entries:
                z.writestr(info, data)


def options(ctx):
    ctx.load('pebble_sdk')

def configure(ctx):
    ctx.load('pebble_sdk')

def build(ctx):
    ctx.load('pebble_sdk')
    build_worker = os.path.exists('worker_src')
    binaries = []
    cached_env = ctx.env
    for platform in ctx.env.TARGET_PLATFORMS:
        ctx.env = ctx.all_envs[platform]
        ctx.set_group(ctx.env.PLATFORM_NAME)
        app_elf = '{}/pebble-app.elf'.format(ctx.env.BUILD_DIR)
        ctx.pbl_build(source=ctx.path.ant_glob('src/c/**/*.c'),
                      target=app_elf, bin_type='app')
        if build_worker:
            worker_elf = '{}/pebble-worker.elf'.format(ctx.env.BUILD_DIR)
            binaries.append({'platform': platform, 'app_elf': app_elf,
                             'worker_elf': worker_elf})
            ctx.pbl_build(source=ctx.path.ant_glob('worker_src/c/**/*.c'),
                          target=worker_elf, bin_type='worker')
        else:
            binaries.append({'platform': platform, 'app_elf': app_elf})
    ctx.env = cached_env
    ctx.set_group('bundle')
    ctx.pbl_bundle(binaries=binaries,
                   js=ctx.path.ant_glob(['src/pkjs/**/*.js',
                                         'src/pkjs/**/*.json']),
                   js_entry_file='src/pkjs/index.js')
    ctx.add_post_fun(mark_permissions)
