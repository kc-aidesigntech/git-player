import { createClient } from "@/lib/supabase/server";
import { DEVICE_GIFS_BUCKET } from "@/lib/types";

type RouteContext = {
  params: Promise<{ id: string }>;
};

export async function GET(_request: Request, context: RouteContext) {
  const { id } = await context.params;
  const supabase = await createClient();

  const { data: gif, error } = await supabase
    .from("gifs")
    .select("id, slug, storage_path, status, title")
    .eq("id", id)
    .eq("status", "ready")
    .maybeSingle();

  if (error || !gif) {
    return Response.json({ error: "GIF not found." }, { status: 404 });
  }

  const { data: blob, error: downloadError } = await supabase.storage
    .from(DEVICE_GIFS_BUCKET)
    .download(gif.storage_path);

  if (downloadError || !blob) {
    return Response.json(
      { error: downloadError?.message ?? "Download failed." },
      { status: 500 },
    );
  }

  const buffer = Buffer.from(await blob.arrayBuffer());
  const filename = `${gif.slug || gif.id}.gif`;

  return new Response(buffer, {
    headers: {
      "Content-Type": "image/gif",
      "Content-Disposition": `attachment; filename="${filename}"`,
      "Content-Length": String(buffer.length),
      "Cache-Control": "private, max-age=3600",
    },
  });
}
