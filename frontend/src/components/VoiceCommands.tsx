// must match kMixingObjects, kMaxPitch and kMaxAgc in backend/src/commands/CommandParser.hpp
const SOUNDS = ['helicopter', 'fan', 'rain', 'wind', 'traffic', 'crowd', 'ocean', 'thunder', 'siren', 'train', 'birds', 'engine'];
const COMMANDS = [
  { say: 'AGC 50', does: 'Evens out their volume, up to 100. 0 turns it off.' },
  { say: 'Pitch minus 6', does: 'Changes their pitch, from minus 12 to plus 12. 0 turns it off.' },
  { say: 'Mixing rain', does: 'Plays a sound with their voice:', options: SOUNDS },
  { say: 'Effect reset', does: 'Turns every effect off.' },
];

export const VoiceCommands = () => (
  <aside className="p-6 rounded-3xl bg-zinc-800 text-sm">
    <h2 className="text-lg font-semibold">Voice commands</h2>
    <p className="text-zinc-300">In a call, hold the round button and say:</p>
    <ul className="mt-4 flex flex-col gap-3">
      {COMMANDS.map(({ say, does, options }) => (
        <li key={say}>
          <p className="text-base font-semibold text-teal-300">“{say}”</p>
          <p className="text-zinc-300">{does}</p>
          {options && (
            <ul className="mt-2 flex flex-wrap gap-1.5 text-xs">
              {options.map((option) => (
                <li key={option} className="px-2.5 py-1 rounded-full bg-zinc-700">{option}</li>
              ))}
            </ul>
          )}
        </li>
      ))}
    </ul>
  </aside>
);
