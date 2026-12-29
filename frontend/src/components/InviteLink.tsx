import { useState } from 'react';
import { CopyIcon } from './icons';

interface InviteLinkProps {
  link: string;
}

export const InviteLink = ({ link }: InviteLinkProps) => {
  const [hasCopied, setHasCopied] = useState(false);

  const handleCopy = () => {
    navigator.clipboard.writeText(link);
    setHasCopied(true);
    setTimeout(() => setHasCopied(false), 2000);
  };

  return (
    <div className="relative w-full max-w-xl h-15 pr-14 sm:pr-20">
      <div className="size-full pl-5 pr-18 sm:pr-24 flex items-center rounded-l-full bg-zinc-950">
        <span className="truncate font-mono text-sm">{link.replace(/^https?:\/\//, '')}</span>
      </div>
      {/* its border has the card's colour, which cuts the curve out of the box behind it */}
      <button
        onClick={handleCopy}
        className="absolute -inset-y-2 -right-2 w-32 sm:w-40 flex items-center justify-center gap-2.5 rounded-full border-8 border-zinc-800 bg-clip-padding bg-[#123b38] text-teal-300 text-lg font-semibold hover:bg-[#17524d] transition-colors"
      >
        <CopyIcon className="size-5" />
        {hasCopied ? 'Copied' : 'Copy'}
      </button>
    </div>
  );
};
