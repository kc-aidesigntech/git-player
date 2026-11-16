import { AuthForm } from "@/components/AuthForm";

type LoginPageProps = {
  searchParams: Promise<{ next?: string; error?: string }>;
};

export default async function LoginPage({ searchParams }: LoginPageProps) {
  const params = await searchParams;
  const nextPath =
    params.next && params.next.startsWith("/") ? params.next : "/upload";

  return (
    <div className="flex flex-col gap-6">
      <header className="text-center">
        <h1 className="font-[family-name:var(--font-display)] text-3xl tracking-tight">
          Log in
        </h1>
        <p className="mt-2 text-[var(--muted)]">
          Sign in to upload and publish device-ready GIFs.
        </p>
      </header>
      {params.error ? (
        <p className="text-center text-sm text-[var(--danger)]">
          Auth callback failed. Try logging in again.
        </p>
      ) : null}
      <AuthForm mode="login" nextPath={nextPath} />
    </div>
  );
}
