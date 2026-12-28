import React, { useRef, useEffect } from 'react';
import type { LogMessage } from '../types';

interface MessageListProps {
  messages: LogMessage[];
}

export const MessageList: React.FC<MessageListProps> = ({ messages }) => {
  const listRef = useRef<HTMLDivElement>(null);

  // scrollIntoView would scroll the page too, away from the call
  const scrollToEnd = (behavior: ScrollBehavior) => {
    listRef.current?.scrollTo({ top: listRef.current.scrollHeight, behavior });
  };

  useEffect(() => scrollToEnd('smooth'), [messages]);

  return (
    // a closed list can't scroll, so catch up when it opens
    <details onToggle={() => scrollToEnd('instant')} className="rounded-3xl bg-zinc-800">
      <summary className="px-6 py-4 rounded-3xl font-semibold cursor-pointer">Activity log</summary>
      <div ref={listRef} className="h-48 mx-6 mb-6 overflow-y-auto font-mono text-sm flex flex-col space-y-1.5">
        {messages.map((msg) => (
          <div 
            key={msg.id} 
            className={`break-words leading-relaxed ${
              msg.type === 'system' ? 'text-blue-400' :
              msg.type === 'error' ? 'text-red-300' :
              msg.type === 'received' ? 'text-gray-300' :
              'text-emerald-400'
            }`}
          >
            <span className="text-zinc-500 mr-3">{'>'}</span>
            {msg.text}
          </div>
        ))}
      </div>
    </details>
  );
};
