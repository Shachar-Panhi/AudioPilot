import type { ButtonHTMLAttributes } from 'react';

// sits on the right end of a black bar. its border has the card's colour, which cuts the curve out of the bar
export const CutButton = (props: ButtonHTMLAttributes<HTMLButtonElement>) => (
  <button
    {...props}
    className="group absolute -inset-y-2 -right-2 w-32 sm:w-40 flex items-center justify-center gap-2.5 rounded-full border-8 border-zinc-800 bg-clip-padding bg-[#123b38] text-teal-300 text-lg font-semibold enabled:hover:bg-[#17524d] transition-colors disabled:bg-zinc-900 disabled:text-zinc-400 disabled:cursor-not-allowed"
  />
);
