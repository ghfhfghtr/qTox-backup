# SPDX-License-Identifier: GPL-3.0-or-later
"""Local-only WavLM / kNN / HiFi-GAN worker. No downloads, no audio files."""
import os
os.environ.setdefault("OMP_NUM_THREADS", "2")
os.environ.setdefault("OPENBLAS_NUM_THREADS", "2")
os.environ["HF_HUB_OFFLINE"] = "1"
import sys, json, base64, wave
from pathlib import Path

def emit(kind, **values):
    print(json.dumps({"type": kind, **values}, ensure_ascii=True), flush=True)

def main():
    request = json.loads(sys.stdin.buffer.readline(40 * 1024 * 1024))
    folder = Path(request["modelDirectory"]).resolve()
    reference = Path(request["referenceAudio"]).resolve()
    quantized = request.get("quantized", True)
    suffix = "_q8" if quantized else ""
    encoder_path = folder / ("wavlm_layer6" + suffix + ".onnx")
    vocoder_path = folder / ("hifigan_knnvc" + suffix + ".onnx")
    if not encoder_path.is_file() or not vocoder_path.is_file() or not reference.is_file():
        raise ValueError("模型或参考音频文件不存在")
    import numpy as np
    import onnxruntime as ort
    ort.disable_telemetry_events()
    options = ort.SessionOptions()
    options.intra_op_num_threads = 2
    options.inter_op_num_threads = 1
    options.log_severity_level = 3
    emit("progress", stage="正在加载本地模型")
    encoder = ort.InferenceSession(str(encoder_path), options, providers=["CPUExecutionProvider"])
    vocoder = ort.InferenceSession(str(vocoder_path), options, providers=["CPUExecutionProvider"])
    if encoder.get_outputs()[0].shape[-1] != 1024 or vocoder.get_inputs()[0].shape[1] != 1024:
        raise ValueError("模型特征维度不匹配，需要 WavLM 第六层与配套 HiFi-GAN")
    with wave.open(str(reference), "rb") as wav:
        channels, width, rate = wav.getnchannels(), wav.getsampwidth(), wav.getframerate()
        if channels not in (1, 2) or width != 2 or rate < 8000 or rate > 96000:
            raise ValueError("参考音频需要 16 位单声道或双声道 WAV")
        reference_pcm = np.frombuffer(wav.readframes(min(wav.getnframes(), rate * 20)), dtype="<i2").astype(np.float32)
    reference_pcm = reference_pcm.reshape(-1, channels).mean(axis=1) / 32768.0
    if reference_pcm.size < rate * 2:
        raise ValueError("参考音频至少需要两秒")
    if np.sqrt(np.mean(reference_pcm ** 2)) < 0.001:
        raise ValueError("参考音频音量过低或只有静音")
    if request.get("probe"):
        emit("ready", encoder=encoder_path.name, vocoder=vocoder_path.name)
        return

    def resample(pcm, source_rate, dest_rate):
        if source_rate == dest_rate:
            return pcm.astype(np.float32, copy=False)
        if source_rate > dest_rate:
            cutoff = 0.94 * dest_rate / source_rate
            x = np.arange(-63, 64, dtype=np.float32)
            taps = cutoff * np.sinc(cutoff * x) * np.hanning(x.size)
            taps /= taps.sum()
            pcm = np.convolve(np.pad(pcm, (63, 63), mode="reflect"), taps, mode="valid").astype(np.float32)
        count = max(1, round(pcm.size * dest_rate / source_rate))
        return np.interp(np.arange(count) * source_rate / dest_rate, np.arange(pcm.size), pcm).astype(np.float32)

    def features(pcm):
        if pcm.size < 640:
            pcm = np.pad(pcm, (0, 640-pcm.size))
        output = encoder.run(None, {encoder.get_inputs()[0].name: np.ascontiguousarray(pcm[None, :], dtype=np.float32)})[0]
        matrix = np.asarray(output[0], dtype=np.float32)
        if matrix.ndim != 2 or matrix.shape[1] != 1024 or not np.isfinite(matrix).all():
            raise ValueError("模型返回了无效特征")
        return matrix

    emit("progress", stage="正在提取参考声线")
    ref = resample(reference_pcm, rate, 16000)
    bank = np.concatenate([features(ref[i:i+96000]) for i in range(0, ref.size, 96000)])
    norms = np.maximum(np.linalg.norm(bank, axis=1, keepdims=True), 1e-8)
    normalized_bank = bank / norms
    raw = base64.b64decode(request["pcm"], validate=True)
    if len(raw) == 0 or len(raw) % 2 or len(raw) > 48000 * 180 * 2:
        raise ValueError("录音数据长度无效")
    source_rate = int(request["rate"])
    if source_rate != 48000:
        raise ValueError("录音采样率必须为 48000")
    source = np.frombuffer(raw, dtype="<i2").astype(np.float32) / 32768.0
    if source.size < 24000:
        raise ValueError("录音太短，请录制至少半秒")
    source = resample(source, 48000, 16000)
    chunks = []
    steps = (source.size + 95999) // 96000
    for index, pos in enumerate(range(0, source.size, 96000)):
        emit("progress", stage=f"正在转换声线（{index+1}/{steps} 段）")
        segment = source[pos:pos+96000]
        query = features(segment)
        normalized_query = query / np.maximum(np.linalg.norm(query, axis=1, keepdims=True), 1e-8)
        k = min(4, bank.shape[0])
        matched = np.empty_like(query)
        for start in range(0, query.shape[0], 64):
            scores = normalized_query[start:start+64] @ normalized_bank.T
            nearest = np.argpartition(scores, scores.shape[1]-k, axis=1)[:, -k:]
            matched[start:start+64] = bank[nearest].mean(axis=1)
        feed = np.ascontiguousarray(matched.T[None, :, :])
        output = vocoder.run(None, {vocoder.get_inputs()[0].name: feed})[0].reshape(-1)
        if not output.size or not np.isfinite(output).all():
            raise ValueError("声码器返回了无效音频")
        # 对齐每段时间，避免特征卷积边界让长消息逐段变短。
        output = np.interp(np.linspace(0, output.size-1, segment.size), np.arange(output.size), output).astype(np.float32)
        if chunks:
            fade = min(160, len(output), len(chunks[-1]))
            output[:fade] *= np.linspace(0, 1, fade)
            chunks[-1][-fade:] *= np.linspace(1, 0, fade)
        chunks.append(output)
    emit("progress", stage="正在整理变声音频")
    output = resample(np.concatenate(chunks), 16000, 48000)
    rms = float(np.sqrt(np.mean(output ** 2)))
    if not np.isfinite(rms) or rms < 0.00001:
        raise ValueError("转换结果无有效声音，已阻止原声回退")
    gain = min(2.0, 0.16 / max(rms, 0.00001), 0.96 / max(float(np.max(np.abs(output))), 0.00001))
    output = np.rint(np.clip(output * gain, -0.96, 0.96) * 32767).astype("<i2")
    emit("done", pcm=base64.b64encode(output.tobytes()).decode("ascii"), rate=48000)

if __name__ == "__main__":
    try:
        main()
    except Exception as error:
        emit("error", message=f"{type(error).__name__}: {str(error)[:400]}")
        sys.exit(1)
