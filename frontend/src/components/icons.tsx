// hidden from screen readers, so the button around it needs text or an aria-label
export const PhoneIcon = ({ className }: { className: string }) => (
  <svg viewBox="0 0 24 24" fill="currentColor" aria-hidden="true" className={className}>
    <path d="M22 16.92v3a2 2 0 0 1-2.18 2 19.79 19.79 0 0 1-8.63-3.07 19.5 19.5 0 0 1-6-6 19.79 19.79 0 0 1-3.07-8.67A2 2 0 0 1 4.11 2h3a2 2 0 0 1 2 1.72 12.84 12.84 0 0 0 .7 2.81 2 2 0 0 1-.45 2.11L8.09 9.91a16 16 0 0 0 6 6l1.27-1.27a2 2 0 0 1 2.11-.45 12.84 12.84 0 0 0 2.81.7A2 2 0 0 1 22 16.92z" />
  </svg>
);

const WAVE_BARS = ['M2 10v3', 'M6 6v11', 'M10 3v18', 'M14 8v7', 'M18 5v13', 'M22 10v3'];

// the bars move while the mouse is over an enabled button with the `group` class
export const WaveIcon = ({ className }: { className: string }) => (
  <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2.2" strokeLinecap="round" aria-hidden="true" className={className}>
    {WAVE_BARS.map((bar, i) => (
      <path
        key={bar}
        d={bar}
        style={{ animationDelay: `${(i % 3) * -0.3}s` }}
        className="origin-center [transform-box:fill-box] motion-safe:group-enabled:group-hover:animate-wave"
      />
    ))}
  </svg>
);

const LOGO_BARS = ['M6 14v4', 'M11 9v14', 'M16 6v20', 'M21 11v10', 'M26 14v4'];

// the same picture as public/favicon.svg
export const LogoIcon = ({ isMoving, className }: { isMoving: boolean; className: string }) => (
  <svg viewBox="0 0 32 32" fill="none" strokeWidth="3" strokeLinecap="round" aria-hidden="true" className={`stroke-teal-400 ${className}`}>
    <rect width="32" height="32" rx="8" className="fill-zinc-900 stroke-none" />
    {LOGO_BARS.map((bar, i) => (
      <path
        key={bar}
        d={bar}
        style={{ animationDelay: `${(i % 3) * -0.3}s` }}
        className={`origin-center [transform-box:fill-box] ${isMoving ? 'motion-safe:animate-wave' : ''}`}
      />
    ))}
  </svg>
);

export const MicIcon = ({ isOff, className }: { isOff: boolean; className: string }) => (
  <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true" className={className}>
    <path d="M12 2a3 3 0 0 0-3 3v7a3 3 0 0 0 6 0V5a3 3 0 0 0-3-3ZM19 10v2a7 7 0 0 1-14 0v-2M12 19v3" />
    {isOff && <path d="M3 3l18 18" />}
  </svg>
);

const LineIcon = ({ d, className }: { d: string; className: string }) => (
  <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2.2" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true" className={className}>
    <path d={d} />
  </svg>
);

export const AlertIcon = ({ className }: { className: string }) => <LineIcon d="M12 5v8M12 18.5v.01" className={className} />;
export const CloseIcon = ({ className }: { className: string }) => <LineIcon d="M6 6l12 12M18 6L6 18" className={className} />;
export const DotsIcon = ({ className }: { className: string }) => <LineIcon d="M5 12v.01M12 12v.01M19 12v.01" className={className} />;
export const CopyIcon = ({ className }: { className: string }) => (
  <LineIcon d="M9 9h10a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2h-8a2 2 0 0 1-2-2zM5 15H4a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2h8a2 2 0 0 1 2 2v1" className={className} />
);
export const LinkIcon = ({ className }: { className: string }) => (
  <LineIcon d="M10 13a5 5 0 0 0 7.54.54l3-3a5 5 0 0 0-7.07-7.07l-1.72 1.71M14 11a5 5 0 0 0-7.54-.54l-3 3a5 5 0 0 0 7.07 7.07l1.71-1.71" className={className} />
);
export const LeaveIcon = ({ className }: { className: string }) => (
  <LineIcon d="M15 4h3a2 2 0 0 1 2 2v12a2 2 0 0 1-2 2h-3M10 8l-4 4 4 4M6 12h9" className={className} />
);
