"use client";

import Link from "next/link";
import { useMemo, useState } from "react";

import { DownloadPackButton } from "@/components/DownloadPackButton";
import { formatBytes, publicStorageUrl } from "@/lib/format";
import type { GifRecord } from "@/lib/types";

type LibraryGridProps = {
  gifs: GifRecord[];
};

export function LibraryGrid({ gifs }: LibraryGridProps) {
  const [selected, setSelected] = useState<Set<string>>(new Set());

  const allIds = useMemo(() => gifs.map((g) => g.id), [gifs]);

  function toggle(id: string) {
    setSelected((prev) => {
      const next = new Set(prev);
      if (next.has(id)) next.delete(id);
      else next.add(id);
      return next;
    });
  }

  function selectAll() {
    setSelected(new Set(allIds));
  }

  function clearSelection() {
    setSelected(new Set());
  }

  if (gifs.length === 0) {
    return (
      <p className="text-[var(--muted)]">
        No device-ready GIFs yet.{" "}
        <Link href="/upload" className="underline">
          Upload one
        </Link>
        .
      </p>
    );
  }

  const packIds = selected.size > 0 ? Array.from(selected) : undefined;

  return (
    <div className="flex flex-col gap-6">
      <div className="flex flex-wrap items-center gap-3 text-sm">
        <DownloadPackButton
          ids={packIds}
          label={
            selected.size > 0
              ? `Download SD pack (${selected.size})`
              : "Download SD pack (all)"
          }
        />
        <button
          type="button"
          onClick={selectAll}
          className="opacity-70 hover:opacity-100"
        >
          Select all
        </button>
        {selected.size > 0 ? (
          <button
            type="button"
            onClick={clearSelection}
            className="opacity-70 hover:opacity-100"
          >
            Clear
          </button>
        ) : null}
      </div>

      <ul className="grid grid-cols-2 gap-4 sm:grid-cols-3 md:grid-cols-4">
        {gifs.map((gif) => {
          const src = publicStorageUrl(gif.storage_path);
          const checked = selected.has(gif.id);
          return (
            <li
              key={gif.id}
              className="relative overflow-hidden rounded-lg border border-[var(--line)] bg-[var(--panel)]"
            >
              <label className="absolute left-2 top-2 z-10">
                <input
                  type="checkbox"
                  checked={checked}
                  onChange={() => toggle(gif.id)}
                  className="h-4 w-4"
                  aria-label={`Select ${gif.title}`}
                />
              </label>
              <Link href={`/library/${gif.id}`} className="block">
                <div className="relative aspect-square bg-[var(--canvas)]">
                  {src ? (
                    // eslint-disable-next-line @next/next/no-img-element -- animated GIF preview from Supabase public URL
                    <img
                      src={src}
                      alt={gif.title}
                      className="h-full w-full object-contain"
                    />
                  ) : (
                    <div className="flex h-full items-center justify-center text-xs text-[var(--muted)]">
                      No preview
                    </div>
                  )}
                </div>
                <div className="flex items-start justify-between gap-2 p-2 text-sm">
                  <span className="line-clamp-2 font-medium">{gif.title}</span>
                  <span className="shrink-0 rounded bg-[var(--badge)] px-1.5 py-0.5 text-xs text-[var(--badge-ink)]">
                    {formatBytes(gif.byte_size)}
                  </span>
                </div>
              </Link>
              <div className="border-t border-[var(--line)] px-2 py-1.5 text-xs">
                <a
                  href={`/api/download/${gif.id}`}
                  className="opacity-80 hover:opacity-100"
                >
                  Download
                </a>
              </div>
            </li>
          );
        })}
      </ul>
    </div>
  );
}
