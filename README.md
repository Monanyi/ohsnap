<h1 align="center">
  <img src="docs/images/ohsnap.png" width="60" height="60" alt=""><br>
  ohsnap
</h1>

<p align="center">在 Windows 上截图、拼长图、贴到桌面。</p>

<p align="center">
  <a href="https://github.com/Monanyi/ohsnap/releases/download/v0.1.1/ohsnap-v0.1.1-windows-x64.zip"><strong>下载 v0.1.1 便携版 · Windows x64</strong></a><br>
  <a href="https://github.com/Monanyi/ohsnap/releases/latest">最新版本</a>
  &nbsp; · &nbsp;
  <a href="#快捷键">快捷键</a>
  &nbsp; · &nbsp;
  <a href="docs/development.md">构建与测试</a>
</p>

![双向滚动截图演示。左侧是正在滚动的示例列表，右侧蓝框标出当前画面在长图中的位置。](docs/images/scroll-capture.png)

## 快速开始

1. 完整解压 ZIP，运行 `ohsnap.exe`。程序常驻系统托盘，无需单独安装 Qt。
2. 按 <kbd>F1</kbd> 后拖动鼠标框选，或单击选中整个屏幕。拖动边框可以调整选区。
3. 按 <kbd>Enter</kbd> 复制，或按 <kbd>Ctrl</kbd> + <kbd>S</kbd> 保存为 PNG、JPEG 或 BMP。

右键单击托盘图标，打开 **设置**，可以更改截图快捷键、保存位置、放大镜和贴图选项。

## 滚动截图

截聊天记录时，可以**从中间开始**，先向上滚到对话开头，再向下滚到最后一条消息。回看时不会重复拼接。

1. 框选网页、文档或聊天窗口中需要滚动的区域，按 <kbd>Ctrl</kbd> + <kbd>L</kbd>。
2. 把鼠标移到选区内，向上或向下滚动。预览中的蓝框标出当前画面在长图中的位置。
3. 检查预览，点击 **复制**、**保存** 或 **贴图**。中途需要切换窗口时，先点 **暂停**，回到原页面后再点 **继续**。

> [!TIP]
> 截评论区时，尽量把视频上下的文字一起框进来，方便定位。如果视频几乎占满选区，可以先暂停播放。

## 桌面贴图

框选后按 <kbd>Ctrl</kbd> + <kbd>T</kbd>，截图会固定在其他窗口上方，方便边看边对照。

- 拖动贴图可以调整位置。用滚轮缩放，按住 <kbd>Ctrl</kbd> 再滚动可调节透明度。
- 查看像素细节时可以放大到 200%。右键菜单可恢复原始大小或取消透明。
- 缩放和透明度只影响显示，复制或保存时始终使用原图。

## 快捷键

| 按键或鼠标操作 | 功能 |
| --- | --- |
| <kbd>F1</kbd> | 开始截图 |
| <kbd>方向键</kbd> | 移动选区 1 像素 |
| <kbd>Shift</kbd> + <kbd>方向键</kbd> | 移动选区 10 像素 |
| <kbd>Enter</kbd> 或双击选区 | 复制选区 |
| <kbd>Ctrl</kbd> + <kbd>L</kbd> | 开始滚动截图 |
| <kbd>Ctrl</kbd> + <kbd>T</kbd> | 将选区贴到桌面 |
| 滚轮 | 缩放贴图 |
| <kbd>Ctrl</kbd> + 滚轮 | 调节贴图透明度 |
| 双击贴图 | 关闭贴图（默认） |
| <kbd>Ctrl</kbd> + <kbd>C</kbd> | 复制选区或贴图 |
| <kbd>Ctrl</kbd> + <kbd>S</kbd> | 保存选区或贴图 |
| <kbd>Esc</kbd> | 取消截图或关闭贴图 |

## 常见问题

<details>
<summary>滚动截图提示「未接上」怎么办？</summary>

已拼好的部分会保留。往回滚到预览中能认出的一段文字，等蓝框跟上后再继续。如果导出时提示最后一段未接上，可以回滚补齐，也可以再点一次原来的按钮，只导出已拼好的部分。

</details>

<details>
<summary>按 F1 没反应怎么办？</summary>

先单击托盘里的 ohsnap 图标开始截图。如果能正常框选，右键单击托盘图标，打开 **设置 → 快捷键**，换一个未被占用的按键组合。

</details>

<details>
<summary>升级便携版时如何保留设置？</summary>

先退出旧版，再把新版完整解压到原目录，保留 `ohsnap.ini`。如果找不到配置文件，可以在 **设置 → 常规 → 配置文件** 中点击 **打开文件夹**。

</details>
