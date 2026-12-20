# gpu-tools：补帧、超分、频带扩展（可复用脚本）

每台要做这些处理的电脑自己部署一套。这里只放脚本；虚拟环境、第三方代码、模型都不进仓库，按下面步骤在本机搭。完整前置条件见 `qi/public/reference/环境搭建说明.md`。

| 脚本 | 做什么 | 用到 |
|---|---|---|
| `scripts/rife_fps.py` | 补帧（25/24 → 30 等） | Practical-RIFE 代码 + RIFE 4.25 模型 |
| `scripts/upscale.py` | 低清素材超分（候选，见 qi-upscale） | spandrel + Real-ESRGAN 模型 |
| `scripts/bwe.py` | 旁白频带扩展（候选） | AP-BWE 代码 + 16k→48k 模型 |
| `scripts/common.py` | 共用：ffmpeg 读写帧 | 带 CUDA 的 ffmpeg |

## 部署目录长什么样（例：`<runtime_root>/gpu-tools`）

| 位置 | 怎么来 |
|---|---|
| `scripts\` | 复制本目录的 `scripts\` |
| `.venv\` | `uv venv --python 3.12 .venv`；`uv pip install --python .venv\Scripts\python.exe torch torchvision torchaudio --index-url https://download.pytorch.org/whl/cu128`；再装 `numpy opencv-python pillow soundfile spandrel` |
| `third_party\Practical-RIFE` | `git clone https://github.com/hzwer/Practical-RIFE.git` |
| `models\rife-4.25\train_log\` | Practical-RIFE README 里 4.25 版模型的下载链接，解压到这里 |
| `models\realesrgan\` | Real-ESRGAN 官方发布页下载 `RealESRGAN_x4plus.pth`、`realesr-general-x4v3.pth`（只做超分时需要） |
| `third_party\AP-BWE`、`models\ap-bwe\16kto48k` | `git clone https://github.com/yxlu-0102/AP-BWE.git`，模型按它的 README 下载（只做频带扩展时需要） |
| `models\yunet\face_detection_yunet_2023mar.onnx` | OpenCV Zoo 的 YuNet 模型（二级调色肤色项用） |

本机配置里填：`gpu_python` = `<部署目录>\.venv\Scripts\python.exe`，`rife_script` = `<部署目录>\scripts\rife_fps.py`，`yunet_model` = 上面 YuNet 的路径。ffmpeg 不在 PATH 里就设环境变量 `GPU_TOOLS_FFMPEG_DIR`。

显卡：主力机是 RTX 4060 Laptop 8 GB。GTX 16 系半精度可能出 NaN（镜头库已遇到过），这类卡上先小段试。

## 来源

2026-10-28 从主力机运行目录 `gpu-tools\scripts` 收进 3.0，去掉了写死的 ffmpeg 路径。
