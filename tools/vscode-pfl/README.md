# Planforge PFL

纯声明式 PFL v1 着色，无运行时代码。将本目录复制到 ~/.vscode/extensions/planforge-local.planforge-pfl-0.1.0 并重载窗口。也可在本目录运行 `python3 package_vsix.py` 或用已安装的 vsce 执行 `vsce package --no-dependencies`，再用 `code --install-extension planforge-pfl-0.1.0.vsix` 安装。

默认关联 .pfl 文件。

测试使用 vscode-textmate 和 vscode-oniguruma。模块可用时运行 `node test.cjs`。macOS 可直接用本机 VS Code 的模块运行以下命令。

```sh
app="/Applications/Visual Studio Code.app/Contents"
VSC_MODULES="$app/Resources/app/node_modules.asar" ELECTRON_RUN_AS_NODE=1 "$app/MacOS/Code" test.cjs
```

手动调用 planforge-cli validate FILE --json 检查业务约束。扩展不执行命令，不上传工程。
