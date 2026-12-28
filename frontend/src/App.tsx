import { useState } from 'react';
import { useCallSession } from './features/call/useCallSession';
import { CallControls } from './components/CallControls';
import { CallTimer } from './components/CallTimer';
import { EffectTiles } from './components/EffectTiles';
import { WaveIcon } from './components/icons';
import { MessageList } from './components/MessageList';
import { SessionId } from './components/SessionId';
import { VoiceCommands } from './components/VoiceCommands';

export default function App() {
  const { messages, status, isConnected, sessionId, isInCall, isPttActive, isMuted, effects, connectToServer, stopCall, connectToPeer, setPtt, toggleMute } = useCallSession('ws://127.0.0.1:8080', 'http://127.0.0.1:8080');
  const [targetId, setTargetId] = useState('');

  return (
    <div className="max-w-5xl mx-auto p-5 font-sans flex flex-col gap-5">
      <header className="flex flex-wrap items-center justify-between gap-x-6 gap-y-3 min-h-12">
        <div className="flex items-center gap-4">
          <h1 className="text-2xl font-bold">AudioPilot</h1>
          <span className="flex items-center gap-2 text-sm text-zinc-300">
            <span className={`size-2.5 rounded-full ${isConnected ? 'bg-teal-400' : 'border-2 border-zinc-400'}`} />
            {isConnected ? 'Connected' : 'Not connected'}
          </span>
        </div>
        {isInCall && <SessionId id={sessionId} />}
      </header>

      <div className="grid lg:grid-cols-[1fr_20rem] gap-5">
        {/* the minimum height keeps the log in place when the state changes */}
        <main className="min-h-120 p-7 rounded-3xl bg-zinc-800 flex flex-col items-center justify-center gap-6">
          {!isConnected && (
            <>
              <img src="/favicon.svg" alt="" className="size-20" />
              <div className="text-center">
                <h2 className="text-2xl font-semibold">Change how a call sounds with your voice</h2>
                <p className="mt-2 text-zinc-300">Connect to get your ID, then share it with the person you want to talk to.</p>
              </div>
              <button
                onClick={connectToServer}
                className="px-10 py-3.5 bg-teal-400 text-teal-950 text-lg font-semibold rounded-full hover:bg-teal-300 transition-colors"
              >
                Connect
              </button>
            </>
          )}

          {isConnected && !isInCall && (
            <div className="w-full max-w-xl flex flex-col gap-8">
              <div className="flex flex-col gap-2">
                <SessionId id={sessionId} />
                <p className="px-5 text-sm text-zinc-300">Send this to your partner so they can call you, or call them below.</p>
              </div>
              <div className="flex flex-col gap-2">
                <label htmlFor="partner-id" className="px-5 text-lg font-semibold">Call someone</label>
                <form
                  onSubmit={(e) => {
                    e.preventDefault();
                    connectToPeer(targetId);
                  }}
                  className="relative h-15 pr-16 sm:pr-20"
                >
                  <input
                    id="partner-id"
                    type="text"
                    value={targetId}
                    onChange={(e) => setTargetId(e.target.value)}
                    placeholder="Paste their ID"
                    autoComplete="off"
                    className="size-full pl-5 pr-16 sm:pr-20 rounded-l-full bg-zinc-950 font-mono text-sm outline-teal-400 focus:outline-1"
                  />
                  {/* its border has the card's colour, which cuts the curve out of the box behind it */}
                  <button
                    type="submit"
                    disabled={!targetId}
                    className="group absolute -inset-y-2 -right-2 w-32 sm:w-40 flex items-center justify-center gap-2.5 rounded-full border-8 border-zinc-800 bg-clip-padding bg-[#123b38] text-teal-300 text-lg font-semibold enabled:hover:bg-[#17524d] transition-colors disabled:bg-zinc-900 disabled:text-zinc-400 disabled:cursor-not-allowed"
                  >
                    <WaveIcon className="size-6" />
                    Call
                  </button>
                </form>
              </div>
            </div>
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
              />
            </>
          )}

          {/* always there, so screen readers announce what appears in it */}
          <p
            role="status"
            className={`min-h-10 line-clamp-2 break-words text-sm text-center ${
              status?.type === 'error' ? 'text-red-300' :
              status?.type === 'received' ? 'text-teal-300' :
              'text-zinc-300'
            }`}
          >
            {status?.text}
          </p>
        </main>
        <VoiceCommands />
      </div>

      <MessageList messages={messages} />
    </div>
  );
}
