import { AuthForm } from "@/components/AuthForm";

export default function SignupPage() {
  return (
    <div className="flex flex-col gap-6">
      <header className="text-center">
        <h1 className="font-[family-name:var(--font-display)] text-3xl tracking-tight">
          Sign up
        </h1>
        <p className="mt-2 text-[var(--muted)]">
          Create an account to compress and publish GIFs.
        </p>
      </header>
      <AuthForm mode="signup" nextPath="/upload" />
    </div>
  );
}
