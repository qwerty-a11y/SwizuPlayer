# Qt 6.12.1 距离场字形缓存修复

上游源码：qtdeclarative v6.12.1，`src/quick/scenegraph/qsgrhidistancefieldglyphcache.cpp`。
许可证：Qt 6.12.1 的 LGPL-3.0 / GPL-3.0 双许可（见 qtdeclarative 源码根目录 LICENSE.*）。

补丁行为：
- 字形纹理按 2 的幂扩容，而不是每新增一批字形就按 allocatedArea 精确重建。
- 扩容时不再整页清零上传；只拷贝旧纹理，并只清零新暴露的右侧/底部条带。
- 不限制字形缓存容量，不修改任何页面大小环境变量。

当前包内置官方 Qt 6.12.1 运行时（`/usr/lib/swizu-player/qt6`），其中
`libQt6Quick.so.6.12.1` 由 qtdeclarative v6.12.1 源码加本补丁、针对官方 Qt 6.12.1
构建。这样各发行版不再依赖系统 Qt 版本。

重建补丁库（针对官方 Qt 6.12.1）：
```bash
curl -L -o qtdeclarative-6.12.1.tar.gz \
  https://codeload.github.com/qt/qtdeclarative/tar.gz/refs/tags/v6.12.1
tar -xzf qtdeclarative-6.12.1.tar.gz
cd qtdeclarative-6.12.1
python3 /path/to/apply-glyph-cache-patch.py .
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH=/path/to/Qt/6.12.1/gcc_64 -DQT_BUILD_TESTS=OFF -DQT_BUILD_EXAMPLES=OFF
ninja -C build lib/libQt6Quick.so.6
patchelf --remove-rpath build/lib/libQt6Quick.so.6.12.1
```

`/usr/bin/swizu-player` 启动脚本把 `LD_LIBRARY_PATH`、`QT_PLUGIN_PATH`、
`QML2_IMPORT_PATH` 指向内置 Qt 运行时，因此不会混用系统 Qt。
