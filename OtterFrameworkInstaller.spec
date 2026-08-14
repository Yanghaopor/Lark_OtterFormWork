# -*- mode: python ; coding: utf-8 -*-
from PyInstaller.utils.hooks import collect_submodules

hiddenimports = []
hiddenimports += collect_submodules('tkinter')


a = Analysis(
    ['D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\installer_gui.py'],
    pathex=[],
    binaries=[],
    datas=[('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterCreat.h', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterDebug.h', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterInput.h', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterLayer.h', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterOnline.h', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterOpenGLRenderer.h', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterPlatform.h', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterPortableOpenGLRenderer.h', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterRaylibRenderer.h', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterRenderer.h', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterText.h', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterWidget.h', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterWindow.h', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterWindowBackend.h', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\OtterWindowFactory.h', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\app', 'app'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\platform', 'platform'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\locales', 'locales'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\packages', 'packages'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\lib', 'lib'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\examples', 'examples'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\tests', 'tests'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\docs', 'docs'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\.claude\\skills', '.claude/skills'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\chrome_elf.dll', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\d3dcompiler_47.dll', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\dxcompiler.dll', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\dxil.dll', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\libcef.dll', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\libEGL.dll', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\libGLESv2.dll', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\raylib.dll', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\vk_swiftshader.dll', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\vulkan-1.dll', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\chrome_100_percent.pak', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\chrome_200_percent.pak', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\resources.pak', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\icudtl.dat', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\vk_swiftshader_icd.json', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\v8_context_snapshot.bin', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\packages.config', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\README_STANDALONE.md', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\LICENSE_APACHE_2_0.txt', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\接口.md', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\UPDATE_v1.0.1.md', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\UPDATE_v1.0.2.md', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\UPDATE_v1.0.6.md', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\UPDATE_v1.0.7.md', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\UPDATE_v1.0.8.md', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\build_cef_bilibili.py', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\build_otter_chrome_libs.py', '.'), ('D:\\CppPorject\\OtterCreat4.0\\OtterFrameworkStandalone\\deploy_otter_framework.py', '.')],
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
