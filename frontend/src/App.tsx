import { useState } from 'react';
import { useCallSession } from './features/call/useCallSession';
import { MessageList } from './components/MessageList';
import { SessionId } from './components/SessionId';
import type { EffectState } from './types';

// e.g. "AGC 50 · Pitch +3 · Mixing: rain"
const describeEffects = ({ agc, pitch, mixing }: EffectState): string => {
  const active = [
    agc !== null ? `AGC ${agc}` : null,
    pitch !== null ? `Pitch ${pitch > 0 ? '+' : ''}${pitch}` : null,
    mixing !== null ? `Mixing: ${mixing}` : null,
  ].filter((part) => part !== null);
  return active.length > 0 ? active.join(' · ') : 'none';
};

export default function App() {
  const { messages, isConnected, sessionId, isInCall, isPttActive, effects, connectToServer, stopCall, connectToPeer } = useCallSession('ws://127.0.0.1:8080', 'http://127.0.0.1:8080');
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

      {/* the minimum height keeps the log in place when the state changes */}
      <main className="min-h-96 p-7 rounded-3xl bg-zinc-800 flex flex-col items-center justify-center gap-6">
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
              <div className="flex gap-3">
                <input
                  id="partner-id"
                  type="text"
                  value={targetId}
                  onChange={(e) => setTargetId(e.target.value)}
                  placeholder="Paste their ID"
                  className="flex-1 min-w-0 px-5 py-3 bg-zinc-950 border border-zinc-500 rounded-full font-mono text-sm focus:outline-none focus:border-teal-400"
                />
                <button
                  onClick={() => connectToPeer(targetId)}
                  disabled={!targetId}
                  className="px-6 py-3 bg-teal-400 text-teal-950 font-semibold rounded-full hover:bg-teal-300 transition-colors disabled:opacity-50 disabled:cursor-not-allowed"
                >
                  Call
                </button>
              </div>
            </div>
          </div>
        )}

        {isInCall && (
          <>
            <h2 className="text-xl font-semibold">In call with partner</h2>
            <p className="text-zinc-300">
              Active effects: <strong className="text-zinc-100">{describeEffects(effects)}</strong>
            </p>
            <p className={`px-6 py-3 rounded-full font-semibold ${isPttActive ? 'bg-teal-400 text-teal-950' : 'bg-zinc-700'}`}>
              {isPttActive ? 'Listening for a command…' : 'Hold Ctrl + Space to give a command'}
            </p>
            <button
              onClick={stopCall}
              className="px-6 py-3 bg-red-600 text-white font-semibold rounded-full hover:bg-red-700 transition-colors"
            >
              End Call
            </button>
          </>
        )}
      </main>

      <MessageList messages={messages} />
    </div>
  );
}
