import { useState } from 'react';
import { CutButton } from './CutButton';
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
      <CutButton onClick={handleCopy}>
        <CopyIcon className="size-5" />
        {hasCopied ? 'Copied' : 'Copy'}
      </CutButton>
    </div>
  );
};
