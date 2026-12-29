import { INVITE_LIFETIME } from './features/call/constants';
import { useCallSession } from './features/call/useCallSession';
import { CallControls } from './components/CallControls';
import { CallTimer } from './components/CallTimer';
import { EffectTiles } from './components/EffectTiles';
import { WaveIcon } from './components/icons';
import { InviteLink } from './components/InviteLink';
import { MessageList } from './components/MessageList';
import { StartView } from './components/StartView';
import { Toasts } from './components/Toasts';
import { VoiceCommands } from './components/VoiceCommands';

const PILL_BUTTON = 'group h-15 px-9 flex items-center gap-3 rounded-full bg-[#123b38] text-teal-300 text-lg font-semibold hover:bg-[#17524d] transition-colors';

export default function App() {
  const { messages, isConnected, isConnecting, inviteLink, invitedRoomId, isInCall, isPttActive, isMuted, effects, connectToServer, createRoom, joinRoom, leaveRoom, stopCall, setPtt, toggleMute, openMicMeter } = useCallSession('ws://127.0.0.1:8080', 'http://127.0.0.1:8080');
  const isReady = isConnected && !isInCall;

  return (
    <div className="max-w-5xl mx-auto p-5 font-sans flex flex-col gap-5">
      <header className="flex items-center gap-4 min-h-12">
        <h1 className="text-2xl font-bold">AudioPilot</h1>
        <span className="flex items-center gap-2 text-sm text-zinc-300">
          <span className={`size-2.5 rounded-full ${isConnected ? 'bg-teal-400' : 'border-2 border-zinc-400'}`} />
          {isConnected ? 'Connected' : 'Not connected'}
        </span>
      </header>

      <div className="grid lg:grid-cols-[1fr_20rem] gap-5">
        {/* the minimum height keeps the log in place when the state changes, and min-w-0 lets the invite link be cut
            off instead of widening the page */}
        <main className="min-w-0 min-h-108 p-7 rounded-3xl bg-zinc-800 flex flex-col items-center justify-center gap-6">
          {!isConnected && (
            <StartView title="AudioPilot" text={isConnecting ? 'Connecting to the server…' : "You're not connected to the server."}>
              <button onClick={connectToServer} className={`${PILL_BUTTON} ${isConnecting ? 'invisible' : ''}`}>Try again</button>
            </StartView>
          )}

          {isReady && !inviteLink && !invitedRoomId && (
            <StartView title="AudioPilot" text="Create a room, then send your partner the link.">
              <button onClick={createRoom} className={PILL_BUTTON}>
                <WaveIcon className="size-6.5" />
                Create room
              </button>
            </StartView>
          )}

          {isReady && inviteLink && (
            <StartView title="Waiting for your partner…" text={`Send them this link. It works for one person, for ${INVITE_LIFETIME}.`} isWaiting>
              <InviteLink link={inviteLink} />
              <button onClick={leaveRoom} className="h-11 px-5 rounded-full text-zinc-300 font-semibold hover:bg-zinc-700 hover:text-zinc-100 transition-colors">
                Cancel
              </button>
            </StartView>
          )}

          {isReady && !inviteLink && invitedRoomId && (
            <StartView title="You're invited to a call" text="Your partner is waiting for you.">
              <button onClick={joinRoom} className={PILL_BUTTON}>
                <WaveIcon className="size-6.5" />
                Join call
              </button>
            </StartView>
          )}

          {isInCall && (
            <>
              <div className="flex items-baseline gap-3">
                <h2 className="text-xl font-semibold">In call with partner</h2>
                <CallTimer />
              </div>
              <EffectTiles effects={effects} />
              <CallControls
                isPttActive={isPttActive}
                isMuted={isMuted}
                onPtt={setPtt}
                onToggleMute={toggleMute}
                onEndCall={stopCall}
                openMicMeter={openMicMeter}
              />
            </>
          )}
        </main>
        <VoiceCommands />
      </div>

      <MessageList messages={messages} />
      <Toasts />
    </div>
  );
}
