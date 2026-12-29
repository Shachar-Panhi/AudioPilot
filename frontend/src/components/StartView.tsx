import type { ReactNode } from 'react';
import { LogoIcon } from './icons';

const PILL = 'group h-15 px-9 flex items-center gap-3 rounded-full text-lg font-semibold transition-colors';
export const PILL_BUTTON = `${PILL} bg-[#123b38] text-teal-300 hover:bg-[#17524d]`;
export const DARK_PILL_BUTTON = `${PILL} bg-zinc-950 hover:bg-zinc-900`;
export const QUIET_BUTTON = 'h-11 px-5 rounded-full text-zinc-300 font-semibold hover:bg-zinc-700 hover:text-zinc-100 transition-colors';

interface StartViewProps {
  title: string;
  text: string;
  isWaiting?: boolean;
  children: ReactNode;
}

// every view outside a call has this layout, so the page doesn't jump between them
export const StartView = ({ title, text, isWaiting = false, children }: StartViewProps) => (
  <>
    <LogoIcon isMoving={isWaiting} className="size-18" />
    <div className="text-center">
      <h2 className="text-2xl font-semibold">{title}</h2>
      <p className="mt-2 text-zinc-300">{text}</p>
    </div>
    {children}
  </>
);
