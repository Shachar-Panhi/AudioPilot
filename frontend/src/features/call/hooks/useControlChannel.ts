import { useCallback, useRef } from 'react';
import {
  EffectsUpdatePacketSchema,
  SttResultPacketSchema,
  type AppendLog,
  type EffectState,
  type PttPacket
} from '../../../types';

export const useControlChannel = (appendLog: AppendLog, onEffects: (effects: EffectState) => void) => {
  const channelRef = useRef<RTCDataChannel | null>(null);

  const handleControlMessage = useCallback((data: string) => {
    try {
      const rawPacket = JSON.parse(data);

      const sttParsed = SttResultPacketSchema.safeParse(rawPacket);
      if (sttParsed.success) {
        const { status, text, command } = sttParsed.data;
        if (status === 'error') {
          appendLog(`Voice command failed: ${text}`, 'system');
        } else if (command) {
          appendLog(`Voice command: ${command} (heard "${text}")`, 'received');
        } else {
          appendLog(text ? `Didn't catch a command (heard "${text}"). Please repeat.` : 'Voice command: no speech detected.', 'system');
        }
        return;
      }

      const effectsParsed = EffectsUpdatePacketSchema.safeParse(rawPacket);
      if (effectsParsed.success) {
        const { agc, pitch, mixing, error } = effectsParsed.data;
        onEffects({ agc, pitch, mixing });
        if (error) {
          appendLog(`Couldn't apply the command: ${error}`, 'system');
        }
      }
    } catch (err) {
      appendLog(`Error processing control message: ${err}`, 'system');
    }
  }, [appendLog, onEffects]);

  const attachControlChannel = useCallback((channel: RTCDataChannel) => {
    channelRef.current = channel;
    channel.onopen = () => {
      appendLog('Control channel open.', 'system');
    };
    channel.onmessage = (event) => handleControlMessage(event.data);
    channel.onclose = () => {
      channelRef.current = null;
      appendLog('Control channel closed.', 'system');
    };
  }, [appendLog, handleControlMessage]);

  // only lets go of the channel, closing the peer connection is what closes it
  const detachControlChannel = useCallback(() => {
    if (channelRef.current) {
      channelRef.current.onopen = null;
      channelRef.current.onmessage = null;
      channelRef.current.onclose = null;
      channelRef.current = null;
    }
  }, []);

  // false if the channel isn't open. it opens a moment after the call starts
  const sendControlPacket = useCallback((packet: PttPacket): boolean => {
    if (channelRef.current?.readyState !== 'open') return false;
    channelRef.current.send(JSON.stringify(packet));
    return true;
  }, []);

  return { attachControlChannel, detachControlChannel, sendControlPacket };
};
