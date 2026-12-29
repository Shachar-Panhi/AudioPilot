import { useEffect, useState } from 'react';
import type { MicMeter } from '../types';

const BARS_PER_SIDE = 12;
const STEP_MS = 60;

// a quiet voice should move the bars and a fan shouldn't. in our recordings a fan is around -55dB, quiet speech -45dB
// and loud speech -28dB
const SILENT_DB = -52;
const LOUD_DB = -28;

const MIN_HEIGHT = 4;
const MAX_HEIGHT = 56;

const toHeight = (level: number): number => {
  const loudness = (20 * Math.log10(level) - SILENT_DB) / (LOUD_DB - SILENT_DB);
  return MIN_HEIGHT + Math.min(1, Math.max(0, loudness)) * (MAX_HEIGHT - MIN_HEIGHT);
};

interface VoiceBarsProps {
  openMicMeter: () => MicMeter | null;
  isTimeShort: boolean;
}

// how loud the user is, on both sides of the hold button. new sound starts at the button and moves outwards
export const VoiceBars = ({ openMicMeter, isTimeShort }: VoiceBarsProps) => {
  const [heights, setHeights] = useState<number[]>(() => Array(BARS_PER_SIDE).fill(MIN_HEIGHT));

  useEffect(() => {
    const meter = openMicMeter();
    // no mic, so the bars stay flat
    if (!meter) return;
    const timer = setInterval(() => {
      const height = toHeight(meter.readLevel());
      setHeights((prev) => [height, ...prev.slice(0, -1)]);
    }, STEP_MS);
    return () => {
      clearInterval(timer);
      meter.close();
    };
  }, [openMicMeter]);

  return ['right-1/2 mr-16 sm:mr-20 left-5 sm:left-8 flex-row-reverse', 'left-1/2 ml-16 sm:ml-20 right-5 sm:right-8'].map((side) => (
    <div key={side} aria-hidden="true" className={`absolute inset-y-0 flex items-center gap-2 overflow-hidden pointer-events-none ${side}`}>
      {heights.map((height, i) => (
        <span
          key={i}
          style={{ height, opacity: 1 - (i / BARS_PER_SIDE) * 0.7 }}
          className={`shrink-0 w-1 rounded-full transition-[height] duration-75 ${isTimeShort ? 'bg-amber-400' : 'bg-teal-400'}`}
        />
      ))}
    </div>
  ));
};
