import type { EffectState } from '../types';

interface EffectTilesProps {
  effects: EffectState;
}

export const EffectTiles = ({ effects: { pitch, agc, mixing } }: EffectTilesProps) => {
  // null means off
  const tiles = [
    { name: 'Pitch', value: pitch !== null && pitch > 0 ? `+${pitch}` : pitch },
    { name: 'AGC', value: agc },
    { name: 'Mixing', value: mixing },
  ];

  return (
    <div className="w-full max-w-lg flex flex-col gap-3 text-center">
      <dl className="grid grid-cols-3 gap-2 sm:gap-3">
        {tiles.map(({ name, value }) => (
          <div
            key={name}
            className={`px-1 py-3 rounded-2xl transition-colors ${
              value !== null ? 'bg-teal-900 text-teal-100' : 'bg-zinc-700/50 text-zinc-300'
            }`}
          >
            <dt className="text-xs sm:text-sm">{name}</dt>
            <dd className="text-sm sm:text-xl font-semibold capitalize">{value ?? 'Off'}</dd>
          </div>
        ))}
      </dl>
      <p className="text-sm text-zinc-300">These change how you hear your partner. They hear no difference.</p>
    </div>
  );
};
