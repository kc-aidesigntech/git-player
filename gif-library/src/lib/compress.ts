import { spawn } from "node:child_process";
import { promises as fs } from "node:fs";
import os from "node:os";
import path from "node:path";

import { MAX_GIF_BYTES, MAX_GIF_DIMENSION } from "@/lib/types";

export type CompressResult = {
  buffer: Buffer;
  width: number;
  height: number;
  byteSize: number;
  originalByteSize: number;
};

export class CompressError extends Error {
  constructor(message: string) {
    super(message);
    this.name = "CompressError";
  }
}

const GIF87A = Buffer.from("GIF87a");
const GIF89A = Buffer.from("GIF89a");

export function assertGifMagic(buffer: Buffer): void {
  if (buffer.length < 6) {
    throw new CompressError("File is too small to be a GIF.");
  }
  const header = buffer.subarray(0, 6);
  if (!header.equals(GIF87A) && !header.equals(GIF89A)) {
    throw new CompressError(
      "Not a real GIF (expected GIF87a/GIF89a magic). WebP/JPEG renamed to .gif are rejected.",
    );
  }
}

async function whichFfmpeg(): Promise<string> {
  return new Promise((resolve, reject) => {
    const child = spawn("ffmpeg", ["-version"]);
    child.on("error", () => {
      reject(
        new CompressError(
          "ffmpeg is not installed or not on PATH. Install ffmpeg locally, or use the Heroku ffmpeg buildpack in production.",
        ),
      );
    });
    child.on("close", (code) => {
      if (code === 0) resolve("ffmpeg");
      else
        reject(
          new CompressError(
            "ffmpeg is not installed or not on PATH. Install ffmpeg locally, or use the Heroku ffmpeg buildpack in production.",
          ),
        );
    });
  });
}

function runFfmpeg(args: string[]): Promise<void> {
  return new Promise((resolve, reject) => {
    const child = spawn("ffmpeg", args, { stdio: ["ignore", "pipe", "pipe"] });
    let stderr = "";
    child.stderr.on("data", (chunk: Buffer) => {
      stderr += chunk.toString();
    });
    child.on("error", () => {
      reject(
        new CompressError(
          "ffmpeg is not installed or not on PATH. Install ffmpeg locally, or use the Heroku ffmpeg buildpack in production.",
        ),
      );
    });
    child.on("close", (code) => {
      if (code === 0) resolve();
      else
        reject(
          new CompressError(
            `ffmpeg failed (exit ${code}). ${stderr.slice(-400)}`,
          ),
        );
    });
  });
}

async function readGifDimensions(
  filePath: string,
): Promise<{ width: number; height: number }> {
  const buf = await fs.readFile(filePath);
  assertGifMagic(buf);
  // Logical screen descriptor follows 6-byte signature
  const width = buf.readUInt16LE(6);
  const height = buf.readUInt16LE(8);
  return { width, height };
}

async function encodeOnce(
  inputPath: string,
  outputPath: string,
  fps: number | null,
): Promise<void> {
  const filter =
    fps === null
      ? `scale='min(${MAX_GIF_DIMENSION},iw)':'min(${MAX_GIF_DIMENSION},ih)':force_original_aspect_ratio=decrease,split[s0][s1];[s0]palettegen=stats_mode=diff[p];[s1][p]paletteuse=dither=bayer:bayer_scale=5`
      : `fps=${fps},scale='min(${MAX_GIF_DIMENSION},iw)':'min(${MAX_GIF_DIMENSION},ih)':force_original_aspect_ratio=decrease,split[s0][s1];[s0]palettegen=stats_mode=diff[p];[s1][p]paletteuse=dither=bayer:bayer_scale=5`;

  await runFfmpeg([
    "-y",
    "-i",
    inputPath,
    "-filter_complex",
    filter,
    "-loop",
    "0",
    "-f",
    "gif",
    outputPath,
  ]);
}

/**
 * Scale longest side to 240, palette-optimize, optionally cap fps until ≤1.5MB.
 */
export async function compressGif(input: Buffer): Promise<CompressResult> {
  assertGifMagic(input);
  await whichFfmpeg();

  const originalByteSize = input.length;
  const tmpDir = await fs.mkdtemp(path.join(os.tmpdir(), "gif-library-"));
  const inputPath = path.join(tmpDir, "input.gif");
  const outputPath = path.join(tmpDir, "output.gif");

  try {
    await fs.writeFile(inputPath, input);

    const fpsAttempts: Array<number | null> = [null, 15, 12, 10, 8];
    let lastSize = originalByteSize;

    for (const fps of fpsAttempts) {
      await encodeOnce(inputPath, outputPath, fps);
      const out = await fs.readFile(outputPath);
      assertGifMagic(out);
      lastSize = out.length;

      if (out.length <= MAX_GIF_BYTES) {
        const { width, height } = await readGifDimensions(outputPath);
        if (width > MAX_GIF_DIMENSION || height > MAX_GIF_DIMENSION) {
          throw new CompressError(
            `Output dimensions ${width}×${height} exceed ${MAX_GIF_DIMENSION}×${MAX_GIF_DIMENSION}.`,
          );
        }
        return {
          buffer: out,
          width,
          height,
          byteSize: out.length,
          originalByteSize,
        };
      }
    }

    throw new CompressError(
      `Compressed GIF is still ${(lastSize / 1024).toFixed(1)} KB (limit ${(MAX_GIF_BYTES / 1024).toFixed(0)} KB). Simplify the source (fewer frames / less detail) and try again.`,
    );
  } finally {
    await fs.rm(tmpDir, { recursive: true, force: true }).catch(() => undefined);
  }
}
