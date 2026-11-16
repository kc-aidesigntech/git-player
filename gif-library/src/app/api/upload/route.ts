import { randomUUID } from "node:crypto";

import { CompressError, compressGif } from "@/lib/compress";
import { slugify } from "@/lib/format";
import { createClient } from "@/lib/supabase/server";
import { DEVICE_GIFS_BUCKET, MAX_GIF_BYTES } from "@/lib/types";

export async function POST(request: Request) {
  const supabase = await createClient();
  const {
    data: { user },
    error: userError,
  } = await supabase.auth.getUser();

  if (userError || !user) {
    return Response.json({ error: "Sign in required." }, { status: 401 });
  }

  let formData: FormData;
  try {
    formData = await request.formData();
  } catch {
    return Response.json({ error: "Invalid multipart body." }, { status: 400 });
  }

  const file = formData.get("file");
  const titleRaw = formData.get("title");

  if (!(file instanceof File)) {
    return Response.json({ error: "Missing file field." }, { status: 400 });
  }

  if (file.size > 40 * 1024 * 1024) {
    return Response.json(
      { error: "Source file too large (max 40 MB before compress)." },
      { status: 400 },
    );
  }

  const title =
    typeof titleRaw === "string" && titleRaw.trim().length > 0
      ? titleRaw.trim()
      : file.name.replace(/\.[^.]+$/, "") || "Untitled GIF";

  const arrayBuffer = await file.arrayBuffer();
  const input = Buffer.from(arrayBuffer);

  let compressed;
  try {
    compressed = await compressGif(input);
  } catch (err) {
    const message =
      err instanceof CompressError
        ? err.message
        : "Compression failed unexpectedly.";
    return Response.json({ error: message }, { status: 422 });
  }

  if (compressed.byteSize > MAX_GIF_BYTES) {
    return Response.json(
      {
        error: `Output ${compressed.byteSize} bytes exceeds ${MAX_GIF_BYTES} byte limit.`,
      },
      { status: 422 },
    );
  }

  const id = randomUUID();
  const slugBase = slugify(title);
  const slug = `${slugBase}-${id.slice(0, 8)}`;
  const storagePath = `${user.id}/${id}.gif`;

  const { error: uploadError } = await supabase.storage
    .from(DEVICE_GIFS_BUCKET)
    .upload(storagePath, compressed.buffer, {
      contentType: "image/gif",
      upsert: false,
    });

  if (uploadError) {
    return Response.json(
      { error: `Storage upload failed: ${uploadError.message}` },
      { status: 500 },
    );
  }

  const { data: row, error: insertError } = await supabase
    .from("gifs")
    .insert({
      id,
      owner_id: user.id,
      title,
      slug,
      original_name: file.name,
      width: compressed.width,
      height: compressed.height,
      byte_size: compressed.byteSize,
      storage_path: storagePath,
      status: "ready",
    })
    .select()
    .single();

  if (insertError) {
    await supabase.storage.from(DEVICE_GIFS_BUCKET).remove([storagePath]);
    return Response.json(
      { error: `Catalog insert failed: ${insertError.message}` },
      { status: 500 },
    );
  }

  return Response.json({
    gif: row,
    originalByteSize: compressed.originalByteSize,
    byteSize: compressed.byteSize,
  });
}
