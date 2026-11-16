import { LibraryGrid } from "@/components/LibraryGrid";
import { createClient } from "@/lib/supabase/server";
import type { GifRecord } from "@/lib/types";

export default async function HomePage() {
  let gifs: GifRecord[] = [];
  let loadError: string | null = null;

  try {
    const supabase = await createClient();
    const { data, error } = await supabase
      .from("gifs")
      .select(
        "id, owner_id, title, slug, original_name, width, height, byte_size, storage_path, status, created_at",
      )
      .eq("status", "ready")
      .order("created_at", { ascending: false });

    if (error) {
      loadError = error.message;
    } else {
      gifs = (data ?? []) as GifRecord[];
    }
  } catch (err) {
    loadError =
      err instanceof Error
        ? err.message
        : "Supabase is not configured. Copy .env.example to .env.local.";
  }

  return (
    <div className="flex flex-col gap-6">
      <header className="flex flex-col gap-2">
        <h1 className="font-[family-name:var(--font-display)] text-3xl tracking-tight sm:text-4xl">
          Device-ready GIF library
        </h1>
        <p className="max-w-2xl text-[var(--muted)]">
          Browse compressed GIFs (≤240×240, ≤1.5&nbsp;MB) and download them for
          your QT Py SD card.
        </p>
      </header>

      {loadError ? (
        <p className="rounded-md border border-[var(--line)] bg-[var(--panel)] p-4 text-sm text-[var(--danger)]">
          Could not load catalog: {loadError}
        </p>
      ) : (
        <LibraryGrid gifs={gifs} />
      )}
    </div>
  );
}
