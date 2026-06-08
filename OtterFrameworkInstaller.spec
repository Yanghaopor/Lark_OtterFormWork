# -*- mode: python ; coding: utf-8 -*-
from PyInstaller.utils.hooks import collect_submodules

hiddenimports = []
hiddenimports += collect_submodules('tkinter')


a = Analysis(
    ['D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\installer_gui.py'],
    pathex=[],
    binaries=[],
    datas=[('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterCreat.h', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterDebug.h', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterInput.h', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterLayer.h', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterOnline.h', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterOpenGLRenderer.h', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterPlatform.h', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterPortableOpenGLRenderer.h', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterRaylibRenderer.h', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterRenderer.h', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterText.h', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterWidget.h', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterWindow.h', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterWindowBackend.h', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterWindowFactory.h', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\app', 'app'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\platform', 'platform'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\locales', 'locales'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\packages', 'packages'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\lib', 'lib'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\chrome_elf.dll', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\d3dcompiler_47.dll', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\dxcompiler.dll', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\dxil.dll', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\libcef.dll', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\libEGL.dll', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\libGLESv2.dll', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\raylib.dll', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\vk_swiftshader.dll', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\vulkan-1.dll', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\chrome_100_percent.pak', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\chrome_200_percent.pak', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\resources.pak', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\icudtl.dat', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\vk_swiftshader_icd.json', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\v8_context_snapshot.bin', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\packages.config', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\README_STANDALONE.md', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\LICENSE_APACHE_2_0.txt', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\UPDATE_v1.0.1.md', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\UPDATE_v1.0.2.md', '.'), ('D:\\AllPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\接口.md', '.')],
    hiddenimports=hiddenimports,
    hookspath=[],
    hooksconfig={},
    runtime_hooks=[],
    excludes=[],
    noarchive=False,
    optimize=0,
)
pyz = PYZ(a.pure)

exe = EXE(
    pyz,
    a.scripts,
    a.binaries,
    a.datas,
    [],
    name='OtterFrameworkInstaller',
    debug=False,
    bootloader_ignore_signals=False,
    strip=False,
    upx=True,
    upx_exclude=[],
    runtime_tmpdir=None,
    console=False,
    disable_windowed_traceback=False,
    argv_emulation=False,
    target_arch=None,
    codesign_identity=None,
    entitlements_file=None,
)
