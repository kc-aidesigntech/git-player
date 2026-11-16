import { redirect } from "next/navigation";

import { UploadForm } from "@/components/UploadForm";
import { createClient } from "@/lib/supabase/server";

export default async function UploadPage() {
  const supabase = await createClient();
  const {
    data: { user },
  } = await supabase.auth.getUser();

  if (!user) {
    redirect("/login?next=/upload");
  }

  return (
    <div className="flex flex-col gap-6">
      <header className="flex flex-col gap-2">
        <h1 className="font-[family-name:var(--font-display)] text-3xl tracking-tight">
          Upload
        </h1>
        <p className="max-w-xl text-[var(--muted)]">
          Drop any GIF. We scale it to 240×240 max, palette-optimize with
          ffmpeg, and reject anything still over 1.5&nbsp;MB.
        </p>
      </header>
      <UploadForm />
    </div>
  );
}
