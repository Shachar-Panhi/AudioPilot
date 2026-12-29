import { cssTransition, ToastContainer } from 'react-toastify/unstyled';

const TOAST_MS = 4000;
const fade = cssTransition({ enter: 'animate-toast-in', exit: 'animate-toast-out' });

// where the toasts from features/call/toasts.tsx show up
export const Toasts = () => (
  <ToastContainer
    position="bottom-right"
    autoClose={TOAST_MS}
    // the hidden bar is what times autoClose
    hideProgressBar
    closeButton={false}
    transition={fade}
    role="status"
    className="right-4 bottom-4 left-4 w-auto items-center pointer-events-none sm:right-6 sm:bottom-6 sm:left-auto sm:items-end"
    toastClassName="mt-2.5 mb-0 w-fit max-w-full sm:max-w-lg min-h-13 p-2 rounded-[1.625rem] border border-zinc-700 bg-zinc-950 text-zinc-100 font-sans text-[0.9375rem] font-semibold shadow-lg shadow-black/40 pointer-events-auto"
  />
);
