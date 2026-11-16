export type GifStatus = "ready" | "failed";

export type GifRecord = {
  id: string;
  owner_id: string;
  title: string;
  slug: string;
  original_name: string;
  width: number;
  height: number;
  byte_size: number;
  storage_path: string;
  status: GifStatus;
  created_at: string;
};

export const MAX_GIF_BYTES = 1536 * 1024;
export const MAX_GIF_DIMENSION = 240;
export const DEVICE_GIFS_BUCKET = "device-gifs";
