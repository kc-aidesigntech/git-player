"use client";

import Link from "next/link";
import { useRouter } from "next/navigation";
import { useState } from "react";

import { formatBytes } from "@/lib/format";

type UploadResponse = {
  gif?: { id: string; title: string; byte_size: number };
  originalByteSize?: number;
  byteSize?: number;
  error?: string;
};

export function UploadForm() {
  const router = useRouter();
  const [title, setTitle] = useState("");
  const [file, setFile] = useState<File | null>(null);
  const [pending, setPending] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [result, setResult] = useState<UploadResponse | null>(null);

  async function onSubmit(event: React.FormEvent) {
    event.preventDefault();
    if (!file) {
      setError("Choose a GIF file first.");
      return;
    }

    setPending(true);
    setError(null);
    setResult(null);

    const body = new FormData();
    body.set("file", file);
    if (title.trim()) body.set("title", title.trim());

    try {
      const res = await fetch("/api/upload", { method: "POST", body });
      const data = (await res.json()) as UploadResponse;
      if (!res.ok) {
        setError(data.error ?? "Upload failed.");
        setPending(false);
        return;
      }
      setResult(data);
      setPending(false);
      router.refresh();
    } catch {
      setError("Network error during upload.");
      setPending(false);
    }
  }

  return (
    <form onSubmit={onSubmit} className="mx-auto flex w-full max-w-lg flex-col gap-5">
      <label className="flex flex-col gap-1 text-sm">
        <span>Title</span>
        <input
          type="text"
          value={title}
          onChange={(e) => setTitle(e.target.value)}
          placeholder="Optional — defaults to filename"
          className="rounded-md border border-[var(--line)] bg-[var(--panel)] px-3 py-2"
        />
      </label>

      <label className="flex cursor-pointer flex-col items-center justify-center gap-2 rounded-lg border border-dashed border-[var(--line)] bg-[var(--panel)] px-6 py-10 text-center">
        <span className="text-sm font-medium">Drop a GIF or click to choose</span>
        <span className="text-xs text-[var(--muted)]">
          Compressed to ≤240×240 and ≤1.5 MB for QT Py / SD card
        </span>
        <input
          type="file"
          accept="image/gif,.gif"
          className="sr-only"
          onChange={(e) => {
            const next = e.target.files?.[0] ?? null;
            setFile(next);
            setResult(null);
            setError(null);
          }}
        />
        {file ? (
          <span className="mt-2 text-sm text-[var(--muted)]">
            {file.name} · {formatBytes(file.size)}
          </span>
        ) : null}
      </label>

      {pending ? (
        <p className="text-sm text-[var(--muted)]" role="status">
          Compressing with ffmpeg… this can take a few seconds.
        </p>
      ) : null}

      {error ? (
        <p className="text-sm text-[var(--danger)]" role="alert">
          {error}
        </p>
      ) : null}

      {result?.gif ? (
        <div className="rounded-md border border-[var(--line)] bg-[var(--panel)] p-4 text-sm">
          <p className="font-medium">Ready: {result.gif.title}</p>
          {result.originalByteSize != null && result.byteSize != null ? (
            <p className="mt-1 text-[var(--muted)]">
              {formatBytes(result.originalByteSize)} → {formatBytes(result.byteSize)}
            </p>
          ) : null}
          <Link
            href={`/library/${result.gif.id}`}
            className="mt-3 inline-block underline"
          >
            View in library
          </Link>
        </div>
      ) : null}

      <button
        type="submit"
        disabled={pending || !file}
        className="rounded-md bg-[var(--accent)] px-4 py-2 font-medium text-[var(--accent-ink)] disabled:opacity-60"
      >
        {pending ? "Compressing…" : "Compress & publish"}
      </button>
    </form>
  );
}
