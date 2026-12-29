import { useState } from 'react';

interface SessionIdProps {
  id: string;
}

export const SessionId = ({ id }: SessionIdProps) => {
  const [hasCopied, setHasCopied] = useState(false);

  const handleCopy = () => {
    navigator.clipboard.writeText(id);
    setHasCopied(true);
    setTimeout(() => setHasCopied(false), 2000);
  };

  return (
    <div className="flex items-center justify-between gap-3 rounded-3xl bg-zinc-950 p-1.5 pl-5 text-sm">
      <div className="min-w-0 break-words">
        Your ID: <strong className="font-mono">{id}</strong>
      </div>
      <button
        onClick={handleCopy}
        className="shrink-0 px-4 py-2 bg-zinc-700 hover:bg-zinc-600 font-semibold rounded-full transition-colors"
      >
        {hasCopied ? 'Copied' : 'Copy'}
      </button>
    </div>
  );
};
