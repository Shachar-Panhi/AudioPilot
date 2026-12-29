import type { ReactNode } from 'react';
import { LogoIcon } from './icons';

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
