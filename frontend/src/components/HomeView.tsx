import { useState } from 'react';
import { CutButton } from './CutButton';
import { LinkIcon, WaveIcon } from './icons';
import { DARK_PILL_BUTTON, PILL_BUTTON, QUIET_BUTTON, StartView } from './StartView';

interface HomeViewProps {
  onCreate: () => void;
  onJoin: (link: string) => void;
}

// create a room, or paste the link of someone else's
export const HomeView = ({ onCreate, onJoin }: HomeViewProps) => {
  const [isJoining, setIsJoining] = useState(false);
  const [link, setLink] = useState('');

  if (isJoining) {
    return (
      <StartView title="Join a room" text="Paste the invite link your partner sent you.">
        <form
          onSubmit={(e) => {
            e.preventDefault();
            onJoin(link);
          }}
          className="relative w-full max-w-xl h-15 pr-14 sm:pr-20"
        >
          <input
            type="text"
            value={link}
            onChange={(e) => setLink(e.target.value)}
            placeholder="Paste the link"
            aria-label="Invite link"
            autoComplete="off"
            autoFocus
            className="size-full pl-5 pr-18 sm:pr-24 rounded-l-full bg-zinc-950 font-mono text-sm outline-teal-400 focus:outline-1"
          />
          <CutButton type="submit" disabled={!link.trim()}>
            <WaveIcon className="size-6" />
            Join
          </CutButton>
        </form>
        <button
          onClick={() => {
            setIsJoining(false);
            setLink('');
          }}
          className={QUIET_BUTTON}
        >
          Back
        </button>
      </StartView>
    );
  }

  return (
    <StartView title="AudioPilot" text="Create a room and send your partner the link, or join theirs.">
      <div className="flex flex-wrap justify-center gap-4">
        <button onClick={onCreate} className={PILL_BUTTON}>
          <WaveIcon className="size-6.5" />
          Create room
        </button>
        <button onClick={() => setIsJoining(true)} className={DARK_PILL_BUTTON}>
          <LinkIcon className="size-5.5" />
          Join room
        </button>
      </div>
    </StartView>
  );
};
