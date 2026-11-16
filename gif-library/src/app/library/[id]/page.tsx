import Link from "next/link";
import { notFound } from "next/navigation";

import { formatBytes, publicStorageUrl } from "@/lib/format";
import { createClient } from "@/lib/supabase/server";
import type { GifRecord } from "@/lib/types";

type DetailPageProps = {
  params: Promise<{ id: string }>;
};

export default async function LibraryDetailPage({ params }: DetailPageProps) {
  const { id } = await params;
  const supabase = await createClient();
  const { data, error } = await supabase
    .from("gifs")
    .select(
      "id, owner_id, title, slug, original_name, width, height, byte_size, storage_path, status, created_at",
    )
    .eq("id", id)
    .eq("status", "ready")
    .maybeSingle();

  if (error || !data) {
    notFound();
  }

  const gif = data as GifRecord;
  const src = publicStorageUrl(gif.storage_path);

  return (
    <div className="flex flex-col gap-6">
      <Link href="/" className="text-sm text-[var(--muted)] underline">
        ← Back to library
      </Link>

      <header className="flex flex-col gap-2">
        <h1 className="font-[family-name:var(--font-display)] text-3xl tracking-tight">
          {gif.title}
        </h1>
        <p className="text-[var(--muted)]">
          {gif.width}×{gif.height} · {formatBytes(gif.byte_size)} · device-ready
        </p>
      </header>

      <div className="mx-auto w-full max-w-sm overflow-hidden rounded-xl border border-[var(--line)] bg-[var(--canvas)]">
        {src ? (
          // eslint-disable-next-line @next/next/no-img-element
          <img src={src} alt={gif.title} className="h-auto w-full object-contain" />
        ) : null}
      </div>

      <div className="flex flex-wrap gap-3 text-sm">
        <a
          href={`/api/download/${gif.id}`}
          className="rounded-md bg-[var(--accent)] px-4 py-2 font-medium text-[var(--accent-ink)]"
        >
          Download GIF
        </a>
        <span className="self-center text-[var(--muted)]">
          Original: {gif.original_name}
        </span>
      </div>
    </div>
  );
}
