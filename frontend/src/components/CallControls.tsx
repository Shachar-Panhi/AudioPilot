import { useEffect, useState } from 'react';
import { PTT_MAX_SECONDS, PTT_WARNING_SECONDS } from '../features/call/constants';
import type { MicMeter } from '../types';
import { MicIcon, PhoneIcon, WaveIcon } from './icons';
import { VoiceBars } from './VoiceBars';

interface CallControlsProps {
  isPttActive: boolean;
  isMuted: boolean;
  onPtt: (active: boolean) => void;
  onToggleMute: () => void;
  onEndCall: () => void;
  openMicMeter: () => MicMeter | null;
}

export const CallControls = ({ isPttActive, isMuted, onPtt, onToggleMute, onEndCall, openMicMeter }: CallControlsProps) => {
  const [secondsLeft, setSecondsLeft] = useState(PTT_MAX_SECONDS);

  useEffect(() => {
    if (!isPttActive) return;
    const timer = setInterval(() => setSecondsLeft((seconds) => Math.max(0, seconds - 1)), 1000);
    return () => {
      clearInterval(timer);
      setSecondsLeft(PTT_MAX_SECONDS);
    };
  }, [isPttActive]);

  const isTimeShort = isPttActive && secondsLeft <= PTT_WARNING_SECONDS;
  // where the ring should be when this second is over, so it moves smoothly and is empty at 0
  const ringLeft = isTimeShort ? Math.max(0, secondsLeft - 1) / PTT_WARNING_SECONDS : 1;

  // the voice bars take their place while the user talks
  const sideButton = `w-1/2 transition ${isPttActive ? 'opacity-0 pointer-events-none' : ''}`;

  const describePtt = (): string => {
    if (!isPttActive) return 'Hold to command (or Ctrl + Space)';
    if (secondsLeft === 0) return 'Time is up, release to send';
    if (isTimeShort) return `Listening… ${secondsLeft} ${secondsLeft === 1 ? 'second' : 'seconds'} left`;
    return 'Listening…';
  };

  return (
    <div className="w-full max-w-lg pt-8 flex flex-col items-center gap-10">
      <div className="relative w-full h-20 flex rounded-full bg-zinc-950">
        <button
          onClick={onToggleMute}
          aria-label="Mute"
          aria-pressed={isMuted}
          className={`${sideButton} pl-5 sm:pl-8 flex flex-col sm:flex-row items-start sm:items-center justify-center sm:justify-start gap-1 sm:gap-3 rounded-l-full text-sm sm:text-base font-semibold hover:bg-zinc-900 ${
            isMuted ? 'text-amber-400' : ''
          }`}
        >
          <MicIcon isOff={isMuted} className="size-7" />
          {isMuted ? 'Muted' : 'Mute'}
        </button>
        <button
          onClick={onEndCall}
          aria-label="End call"
          className={`${sideButton} pr-5 sm:pr-8 flex flex-col-reverse sm:flex-row items-end sm:items-center justify-center sm:justify-end gap-1 sm:gap-3 rounded-r-full text-sm sm:text-base font-semibold hover:bg-zinc-900`}
        >
          End
          <PhoneIcon className="size-7 rotate-135 text-red-400" />
        </button>
        {isPttActive && <VoiceBars openMicMeter={openMicMeter} isTimeShort={isTimeShort} />}

        <button
          onPointerDown={(e) => {
            if (e.button !== 0) return;
            // so letting go outside the button still ends the hold
            e.currentTarget.setPointerCapture(e.pointerId);
            onPtt(true);
          }}
          onLostPointerCapture={() => onPtt(false)}
          // releasing Space is handled in usePushToTalk
          onKeyDown={(e) => {
            if (e.code === 'Space' && !e.repeat) onPtt(true);
          }}
          // a long press on a touch screen opens it
          onContextMenu={(e) => e.preventDefault()}
          aria-label="Hold to give a voice command"
          aria-pressed={isPttActive}
          className={`absolute top-1/2 left-1/2 -translate-1/2 size-28 sm:size-36 grid place-items-center rounded-full border-12 border-zinc-800 bg-[#123b38] touch-none select-none transition-colors ${
            isPttActive ? 'text-teal-100' : 'text-teal-300'
          }`}
        >
          <WaveIcon className="size-10 sm:size-12" />
          <svg
            viewBox="0 0 144 144"
            fill="none"
            strokeWidth="5"
            strokeLinecap="round"
            aria-hidden="true"
            className={`absolute -inset-3 -rotate-90 ${isTimeShort ? '' : 'opacity-0'}`}
          >
            <circle cx="72" cy="72" r="66" className="stroke-zinc-700" />
            <circle
              cx="72"
              cy="72"
              r="66"
              pathLength="100"
              strokeDasharray="100"
              strokeDashoffset={100 - ringLeft * 100}
              className={`stroke-amber-400 ${isTimeShort ? 'transition-[stroke-dashoffset] duration-1000 ease-linear' : ''}`}
            />
          </svg>
        </button>
      </div>
      <p className="text-sm text-zinc-300">{describePtt()}</p>
    </div>
  );
};
