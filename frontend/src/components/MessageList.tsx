import React, { useRef, useEffect } from 'react';
import type { LogMessage } from '../types';

interface MessageListProps {
  messages: LogMessage[];
}

export const MessageList: React.FC<MessageListProps> = ({ messages }) => {
  const listRef = useRef<HTMLDivElement>(null);

  // scrollIntoView would scroll the page too, away from the call
  useEffect(() => {
    listRef.current?.scrollTo({ top: listRef.current.scrollHeight, behavior: 'smooth' });
  }, [messages]);

  return (
    <section className="p-6 rounded-3xl bg-zinc-800">
      <h2 className="mb-3 font-semibold">Activity log</h2>
      <div ref={listRef} className="h-48 overflow-y-auto font-mono text-sm flex flex-col space-y-1.5">
        {messages.map((msg) => (
          <div 
            key={msg.id} 
            className={`break-words leading-relaxed ${
              msg.type === 'system' ? 'text-blue-400' :
              msg.type === 'received' ? 'text-gray-300' :
              'text-emerald-400'
            }`}
          >
            <span className="text-zinc-500 mr-3">{'>'}</span>
            {msg.text}
          </div>
        ))}
      </div>
    </section>
  );
};
