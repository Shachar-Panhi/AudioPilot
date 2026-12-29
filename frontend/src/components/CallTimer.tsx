import { useEffect, useState } from 'react';

const formatDuration = (totalSeconds: number): string => {
  const hours = Math.floor(totalSeconds / 3600);
  const minutes = Math.floor(totalSeconds / 60) % 60;
  const seconds = String(totalSeconds % 60).padStart(2, '0');
  return hours > 0 ? `${hours}:${String(minutes).padStart(2, '0')}:${seconds}` : `${minutes}:${seconds}`;
};

// counts from when it's first shown, so only render it during a call
export const CallTimer = () => {
  const [startedAt] = useState(() => Date.now());
  const [now, setNow] = useState(startedAt);

  // reads the clock instead of counting ticks, because browsers slow timers down in background tabs
  useEffect(() => {
    const timer = setInterval(() => setNow(Date.now()), 1000);
    return () => clearInterval(timer);
  }, []);

  return (
    <span role="timer" className="text-zinc-300 tabular-nums">
      {formatDuration(Math.round((now - startedAt) / 1000))}
    </span>
  );
};
