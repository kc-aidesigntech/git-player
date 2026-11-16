import Link from "next/link";

import { SignOutButton } from "@/components/SignOutButton";
import { createClient } from "@/lib/supabase/server";

export async function SiteHeader() {
  let email: string | null = null;

  try {
    const supabase = await createClient();
    const {
      data: { user },
    } = await supabase.auth.getUser();
    email = user?.email ?? null;
  } catch {
    email = null;
  }

  return (
    <header className="border-b border-[var(--line)] bg-[var(--panel)]/80 backdrop-blur">
      <div className="mx-auto flex w-full max-w-5xl items-center justify-between gap-4 px-4 py-3">
        <Link
          href="/"
          className="font-[family-name:var(--font-display)] text-lg tracking-tight"
        >
          GIF Library
        </Link>
        <nav className="flex items-center gap-3 text-sm">
          <Link href="/" className="opacity-80 hover:opacity-100">
            Browse
          </Link>
          {email ? (
            <>
              <Link
                href="/upload"
                className="rounded-md bg-[var(--accent)] px-3 py-1.5 text-[var(--accent-ink)] hover:brightness-110"
              >
                Upload
              </Link>
              <span className="hidden max-w-[12rem] truncate text-[var(--muted)] sm:inline">
                {email}
              </span>
              <SignOutButton />
            </>
          ) : (
            <>
              <Link href="/login" className="opacity-80 hover:opacity-100">
                Log in
              </Link>
              <Link
                href="/signup"
                className="rounded-md bg-[var(--accent)] px-3 py-1.5 text-[var(--accent-ink)] hover:brightness-110"
              >
                Sign up
              </Link>
            </>
          )}
        </nav>
      </div>
    </header>
  );
}
