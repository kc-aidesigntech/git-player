import { ZipArchive } from "archiver";
import { PassThrough } from "node:stream";

import { createClient } from "@/lib/supabase/server";
import { DEVICE_GIFS_BUCKET, type GifRecord } from "@/lib/types";

export async function POST(request: Request) {
  const supabase = await createClient();

  let ids: string[] | null = null;
  try {
    const body = (await request.json()) as { ids?: string[] };
    if (Array.isArray(body.ids) && body.ids.length > 0) {
      ids = body.ids.filter((id) => typeof id === "string");
    }
  } catch {
    // empty body → all ready
  }

  let query = supabase
    .from("gifs")
    .select(
      "id, owner_id, title, slug, original_name, width, height, byte_size, storage_path, status, created_at",
    )
    .eq("status", "ready")
    .order("created_at", { ascending: false });

  if (ids && ids.length > 0) {
    query = query.in("id", ids);
  }

  const { data, error } = await query;
  if (error) {
    return Response.json({ error: error.message }, { status: 500 });
  }

  const gifs = (data ?? []) as GifRecord[];
  if (gifs.length === 0) {
    return Response.json({ error: "No ready GIFs to pack." }, { status: 404 });
  }

  const passThrough = new PassThrough();
  const archive = new ZipArchive({ zlib: { level: 9 } });
  archive.on("error", (err: Error) => {
    passThrough.destroy(err);
  });
  archive.pipe(passThrough);

  const streamPromise = (async () => {
    const usedNames = new Set<string>();
    for (const gif of gifs) {
      const { data: blob, error: dlError } = await supabase.storage
        .from(DEVICE_GIFS_BUCKET)
        .download(gif.storage_path);
      if (dlError || !blob) continue;

      let name = `${gif.slug || gif.id}.gif`;
      if (usedNames.has(name)) {
        name = `${gif.slug || gif.id}-${gif.id.slice(0, 6)}.gif`;
      }
      usedNames.add(name);
      archive.append(Buffer.from(await blob.arrayBuffer()), { name });
    }
    await archive.finalize();
  })();

  streamPromise.catch((err) => {
    passThrough.destroy(err instanceof Error ? err : new Error(String(err)));
  });

  const webStream = new ReadableStream({
    start(controller) {
      passThrough.on("data", (chunk: Buffer) => {
        controller.enqueue(new Uint8Array(chunk));
      });
      passThrough.on("end", () => controller.close());
      passThrough.on("error", (err) => controller.error(err));
    },
    cancel() {
      archive.abort();
      passThrough.destroy();
    },
  });

  return new Response(webStream, {
    headers: {
      "Content-Type": "application/zip",
      "Content-Disposition": 'attachment; filename="sd-pack.zip"',
      "Cache-Control": "no-store",
    },
  });
}
