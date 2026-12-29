import type { ReactNode } from 'react';
import { toast, type Id } from 'react-toastify/unstyled';
import { AlertIcon, CloseIcon, DotsIcon, LeaveIcon, MicIcon, WaveIcon } from '../../components/icons';

const ICON_SIZE = 'size-4.5';

const KINDS = {
  received: { icon: <WaveIcon className={ICON_SIZE} />, colours: 'bg-[#123b38] text-teal-300' },
  left: { icon: <LeaveIcon className={ICON_SIZE} />, colours: 'bg-zinc-700 text-zinc-100' },
  working: { icon: <DotsIcon className={ICON_SIZE} />, colours: 'bg-zinc-700 text-zinc-100' },
  error: { icon: <AlertIcon className={ICON_SIZE} />, colours: 'bg-red-950 text-red-300' },
  noMic: { icon: <MicIcon isOff className={ICON_SIZE} />, colours: 'bg-red-950 text-red-300' },
} satisfies Record<string, { icon: ReactNode; colours: string }>;

export type ToastKind = keyof typeof KINDS;

let workingId: Id = '';

const renderToast = (text: string, kind: ToastKind) => (
  <div className="flex items-center gap-3 pr-3">
    <span className={`shrink-0 size-8 grid place-items-center rounded-full ${KINDS[kind].colours}`}>{KINDS[kind].icon}</span>
    <span className="line-clamp-3 break-words">{text}</span>
  </div>
);

export const showToast = (text: string, kind: ToastKind) => {
  const isProblem = kind === 'error' || kind === 'noMic';
  const options = {
    role: isProblem ? 'alert' : 'status',
    // without a mic the whole call is affected, so it stays until the user closes it
    ...(kind === 'noMic' && {
      autoClose: false as const,
      closeButton: ({ closeToast }: { closeToast: () => void }) => (
        <button onClick={closeToast} aria-label="Close" className="shrink-0 size-8 grid place-items-center rounded-full text-zinc-300 hover:bg-zinc-800">
          <CloseIcon className="size-4" />
        </button>
      ),
    }),
  };

  // turns "Working on it…" into its result. the new id frees workingId's toast for the next command
  if (toast.isActive(workingId)) {
    toast.update(workingId, { autoClose: null, ...options, delay: null, toastId: `after-${workingId}`, render: renderToast(text, kind) });
  } else {
    toast(renderToast(text, kind), { icon: false, ...options });
  }
};

// stays until showToast replaces it, so the server has to answer every release
export const showWorkingToast = () => {
  if (toast.isActive(workingId)) return;
  workingId = toast(renderToast('Working on it…', 'working'), { icon: false, autoClose: false });
};

export const hideWorkingToast = () => toast.dismiss(workingId);

export const clearToasts = () => toast.dismiss();
