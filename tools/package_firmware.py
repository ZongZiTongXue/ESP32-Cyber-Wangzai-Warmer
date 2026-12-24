"""核验同一次 ESP-IDF 构建的应用与完整镜像，按版本输出网页升级包和完整烧录包或通用包。"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
from zipfile import ZIP_DEFLATED, ZipFile

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / 'build'


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def read_json(name, build):
    return json.loads((build / name).read_text(encoding='utf-8'))


def package(dest, layout=None, build=BUILD):
    desc = read_json('project_description.json', build)
    cfg = read_json('config/sdkconfig.json', build)
    args = read_json('flasher_args.json', build)
    version = desc['project_version']
    board_header = (ROOT / 'main/board_legacy_local.h') if cfg.get('WANGZAI_BOARD_PCB_2_5_6') else (ROOT / 'main/board.h')
    board_match = re.search(r'#define\s+BOARD_HW_VERSION\s+"([\d.]+)"', board_header.read_text(encoding='utf-8'))
    if not board_match and (ROOT / 'main/board_legacy_local.h').exists():
        board_match = re.search(r'#define\s+BOARD_HW_VERSION\s+"([\d.]+)"', (ROOT / 'main/board_legacy_local.h').read_text(encoding='utf-8'))
    require(board_match, '找不到板型配置')
    board = board_match.group(1)
    require(re.fullmatch(r'\d+\.\d+\.\d+', version) and
            f'set(PROJECT_VER "{version}")' in (ROOT / 'CMakeLists.txt').read_text(encoding='utf-8'),
            '构建版本不匹配，请重新编译')
    require(desc['target'] == 'esp32c3' and desc['project_name'] == 'wangzai_warmer' and
            cfg['ESPTOOLPY_FLASHSIZE'] == '4MB' and
            (cfg.get('WANGZAI_BATT_TEMP') or cfg.get('WANGZAI_BOARD_PCB_2_5_6') or board == '2.5.6') and
            not cfg['WANGZAI_DEBUG_DEFAULT'], '目标、Flash 或发布配置不匹配')
    require(not any(cfg.get(k) for k in ('WANGZAI_API_KEY', 'WANGZAI_UAPI_KEY', 'WANGZAI_ENROLL_TOKEN')),
            '发布构建不应包含个人配置')
    require(args['flash_settings'] == {'flash_mode': 'dio', 'flash_size': '4MB', 'flash_freq': '80m'} and
            cfg['ESP_PHY_MAX_WIFI_TX_POWER'] == 20, '烧录参数或 Wi-Fi 上限不匹配')
    app = (build / args['app']['file']).read_bytes()
    factory_path = build / 'factory.bin'
    if not factory_path.exists(): factory_path = build / 'merged-binary.bin'
    factory = factory_path.read_bytes()
    require(app[0] == 0xe9 and app[12:14] == b'\x05\x00' and
            struct.unpack_from('<I', app, 32)[0] == 0xabcd5432 and
            app[48:80].split(b'\0')[0] == version.encode() and
            app[80:112].split(b'\0')[0] == b'wangzai_warmer' and
            f'WZ-HW-{board}\0'.encode() in app and hashlib.sha256(app[:-32]).digest() == app[-32:],
            '应用镜像校验失败')
    files = {int(addr, 0): path for addr, path in args['flash_files'].items()}
    require(set(files) == {0, 0x8000, 0xe000, 0x20000} and len(app) <= 0x1b0000 and
            factory[0x20000:] == app, '完整镜像与应用或布局不一致，请重新执行 merge-bin')
    for offset, path in files.items():
        data = (build / path).read_bytes()
        require(factory[offset:offset+len(data)] == data, f'合并内容不一致 {path}')
    prefix = f'Wangzai_HandWarmer_{board}_{version}'
    if layout is None:
        layout = 'universal'
    ota = '''网页 OTA 专用 · 可从 3.2.6 直接升级

1. 停止加热，确认供电充足，保持网络稳定。
2. 在设备网页进入「设置 → 系统升级」，选择解压得到的 .bin 文件。
3. 等待自动重启，刷新网页并确认版本。无需先安装中间版本。

网页升级保留配置。旧版关闭限功率的设置会调整到 18 W，已设定的 1–30 W 保留。
本文件仅含应用，不能从地址 0 烧录，也不能用于空白芯片。'''
    flash = '''完整固件 · USB 烧录

1. 停止加热，保持供电稳定。在烧录工具中选择解压得到的 .bin 文件。
2. 芯片 ESP32-C3，Flash 4 MB，DIO，80 MHz，起始地址 0x0000。
3. 单文件写入完成后重启，确认版本。文件已包含引导程序、分区表、初始 OTA 数据和应用。

从地址 0 写入会覆盖已保存的配置。请勿把完整文件上传到 3.2.6 的网页。'''
    if layout == 'split':
        images = [('OTA_ONLY', app, ota), ('FULL_0x0000', factory, flash)]
    else:
        images = [('UNIVERSAL', factory, flash + '''

运行 3.3.2 或后续兼容版本且分区一致时，也可在网页「设置 → 系统升级」上传同一 .bin。
网页只更新应用，保留配置。升级前停止加热，保持供电与网络稳定。''')]
    dest.mkdir(exist_ok=True, parents=True)
    files = {}
    for suffix, data, usage in images:
        stem = f'{prefix}_{suffix}'
        name = stem + '.bin'
        checksum = f'{hashlib.sha256(data).hexdigest()}  {name}\n'
        readme = f'''旺仔暖手罐 Pro · 仅限 PCB {board} · 固件 {version}
{name}

{usage}

请核对板型，完成后复核温度保护、电流采样方向、电压校准和功率限制。'''
        files[stem] = {name: data, 'README.txt': readme.encode('utf-8-sig'),
                       'SHA256SUMS.txt': checksum.encode('ascii')}
    require(not any((dest / (stem + ext)).exists() for stem in files for ext in ('.bin', '.zip')),
            '同名文件已存在，请选择空的输出目录')
    for stem, contents in files.items():
        archive = dest / (stem + '.zip')
        binary = dest / (stem + '.bin')
        with binary.open('xb') as f:
            f.write(contents[binary.name])
        with ZipFile(archive, 'x', ZIP_DEFLATED) as z:
            for name, data in contents.items():
                z.writestr(name, data)
        with ZipFile(archive) as z:
            require(binary.read_bytes() == contents[binary.name] and
                    all(z.read(name) == data for name, data in contents.items()), '固件或压缩包回读失败')
        print(archive, contents['SHA256SUMS.txt'].decode(), sep='\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, default=BUILD / 'package')
    parser.add_argument('--build-dir', type=Path, default=BUILD, help='构建目录，默认 build')
    parser.add_argument('--layout', choices=('split', 'universal'),
                        help='按用途输出 OTA_ONLY 和 FULL，或指定 universal 输出单个通用镜像')
    args = parser.parse_args()
    package(args.out, args.layout, args.build_dir.resolve())
