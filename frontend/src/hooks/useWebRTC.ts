import { useState, useRef, useCallback, useEffect } from 'react';
import axios from 'axios';
import { 
  ConnectionPacketSchema, 
  SdpPacketSchema, 
  IcePacketSchema, 
  ApiResponsePacketSchema,
  SttResultPacketSchema,
  EffectsUpdatePacketSchema,
  type EffectState,
  type PttPacket,
  type LogMessage, 
  type MessageType 
} from '../types';

// keep recording briefly after release so the end of the last word reaches the server. with 250ms, recordings
// often ended right after the last word and came out garbled
const PTT_RELEASE_TAIL_MS = 450;

const NO_EFFECTS: EffectState = { agc: null, pitch: null, mixing: null };

export const useWebRTC = (wsUrl: string, apiUrl: string) => {
  const [messages, setMessages] = useState<LogMessage[]>([]);
  const [isConnected, setIsConnected] = useState<boolean>(false);
  const [sessionId, setSessionId] = useState<string>('');
  const [isInCall, setIsInCall] = useState<boolean>(false);
  const [isPttActive, setIsPttActive] = useState<boolean>(false);
  const [effects, setEffects] = useState<EffectState>(NO_EFFECTS);
  
  const isMountedRef = useRef<boolean>(true);
  const wsRef = useRef<WebSocket | null>(null);
  const pcRef = useRef<RTCPeerConnection | null>(null);
  const controlChannelRef = useRef<RTCDataChannel | null>(null);
  const streamRef = useRef<MediaStream | null>(null);
  const micPromiseRef = useRef<Promise<void> | null>(null);
  const messageIdRef = useRef<number>(0);
  const sessionIdRef = useRef<string>('');
  const iceCandidateQueueRef = useRef<RTCIceCandidateInit[]>([]);
  const remoteAudioRef = useRef<HTMLAudioElement | null>(null);
  const pttActiveRef = useRef<boolean>(false);
  const isInCallRef = useRef<boolean>(false);
  const pttStopTimerRef = useRef<number | null>(null);

  const appendLog = useCallback((text: string, type: MessageType) => {
    if (!isMountedRef.current) return;
    setMessages((prev) => [
      ...prev,
      { id: messageIdRef.current++, text, type },
    ]);
  }, []);

  const cleanupCall = useCallback(() => {
    if (streamRef.current) {
      streamRef.current.getTracks().forEach((track) => track.stop());
      streamRef.current = null;
    }
    if (controlChannelRef.current) {
      // closed along with the peer connection below
      controlChannelRef.current.onopen = null;
      controlChannelRef.current.onmessage = null;
      controlChannelRef.current.onclose = null;
      controlChannelRef.current = null;
    }
    if (pcRef.current) {
      pcRef.current.close();
      pcRef.current = null;
    }
    if (remoteAudioRef.current) {
      remoteAudioRef.current.srcObject = null;
    }
    micPromiseRef.current = null;
    iceCandidateQueueRef.current = [];
    if (pttStopTimerRef.current !== null) {
      window.clearTimeout(pttStopTimerRef.current);
      pttStopTimerRef.current = null;
    }
    pttActiveRef.current = false;
    if (isMountedRef.current) {
      setIsInCall(false);
      setIsPttActive(false);
      setEffects(NO_EFFECTS);
      isInCallRef.current = false;
    }
  }, []);

  const sendPtt = useCallback((active: boolean) => {
    const channel = controlChannelRef.current;
    // the channel opens a moment after the call starts
    if (channel?.readyState !== 'open') {
      appendLog(`PTT ${active ? 'start' : 'stop'} failed: the control channel isn't open.`, 'system');

      if (active) {
        pttActiveRef.current = false;
        setIsPttActive(false);
      }
      return;
    }

    const packet: PttPacket = { type: 'ptt', active };
    channel.send(JSON.stringify(packet));
    appendLog(
      active ? 'PTT activated - audio is being buffered.' : 'PTT released - buffered audio sent.',
      'system'
    );
  }, [appendLog]);

  const setPtt = useCallback((active: boolean) => {
    if (!sessionIdRef.current || !isInCallRef.current || pttActiveRef.current === active) {
      return;
    }

    pttActiveRef.current = active;
    setIsPttActive(active);

    if (active) {
      // pressed again while the previous release is still in its tail: the server is still recording, so just carry on
      if (pttStopTimerRef.current !== null) {
        window.clearTimeout(pttStopTimerRef.current);
        pttStopTimerRef.current = null;
        return;
      }
      sendPtt(true);
      return;
    }

    pttStopTimerRef.current = window.setTimeout(() => {
      pttStopTimerRef.current = null;
      sendPtt(false);
    }, PTT_RELEASE_TAIL_MS);
  }, [sendPtt]);

  useEffect(() => {
    const handleKeyDown = (e: KeyboardEvent) => {
      if (e.repeat) return;
      if (e.ctrlKey && e.code === 'Space') {
        e.preventDefault();
        setPtt(true);
      }
    };

    const handleKeyUp = (e: KeyboardEvent) => {
      if (e.code === 'Space' || e.key === 'Control') {
        setPtt(false);
      }
    };

    window.addEventListener('keydown', handleKeyDown);
    window.addEventListener('keyup', handleKeyUp);

    return () => {
      window.removeEventListener('keydown', handleKeyDown);
      window.removeEventListener('keyup', handleKeyUp);
    };
  }, [setPtt]);

  useEffect(() => {
    isMountedRef.current = true;
    remoteAudioRef.current = new Audio();
    remoteAudioRef.current.autoplay = true;

    return () => {
      isMountedRef.current = false;
      if (remoteAudioRef.current) {
        remoteAudioRef.current.srcObject = null;
        remoteAudioRef.current = null;
      }
      if (wsRef.current) {
        wsRef.current.onopen = null;
        wsRef.current.onmessage = null;
        wsRef.current.onerror = null;
        wsRef.current.onclose = null;
        wsRef.current.close();
        wsRef.current = null;
      }
      cleanupCall();
    };
  }, [cleanupCall]);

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
        setEffects({ agc, pitch, mixing });
        if (error) {
          appendLog(`Couldn't apply the command: ${error}`, 'system');
        }
      }
    } catch (err) {
      appendLog(`Error processing control message: ${err}`, 'system');
    }
  }, [appendLog]);

  const initCall = useCallback(async () => {
    if (pcRef.current) {
      if (micPromiseRef.current) {
        await micPromiseRef.current;
      }
      return;
    }

    const pc = new RTCPeerConnection();
    pcRef.current = pc;
    iceCandidateQueueRef.current = [];

    pc.onicecandidate = (event) => {
      if (event.candidate && wsRef.current?.readyState === WebSocket.OPEN) {
        wsRef.current.send(JSON.stringify({
          session_id: sessionIdRef.current,
          candidate: event.candidate.candidate,
          sdpMid: event.candidate.sdpMid
        }));
      }
    };

    pc.ontrack = (event) => {
      appendLog('Received remote media track from partner.', 'system');
      if (remoteAudioRef.current) {
        if (event.streams && event.streams.length > 0) {
          remoteAudioRef.current.srcObject = event.streams[0];
        } else {
          remoteAudioRef.current.srcObject = new MediaStream([event.track]);
        }
      }
    };

    // the server creates the control channel, since it's the one sending the offer
    pc.ondatachannel = ({ channel }) => {
      controlChannelRef.current = channel;
      channel.onopen = () => {
        appendLog('Control channel open.', 'system');
      };
      channel.onmessage = (event) => handleControlMessage(event.data);
      channel.onclose = () => {
        controlChannelRef.current = null;
        appendLog('Control channel closed.', 'system');
      };
    };

    appendLog('Requesting microphone access...', 'system');
    const micPromise = navigator.mediaDevices.getUserMedia({ 
      // the browser's AGC off: the server levels each listener's incoming voice, and two AGCs in a row fight
      audio: { sampleRate: 16000, channelCount: 1, echoCancellation: true, noiseSuppression: true, autoGainControl: false } 
    }).then(stream => {
      if (!pcRef.current) {
        stream.getTracks().forEach((track) => track.stop());
        return;
      }
      streamRef.current = stream;
      stream.getTracks().forEach((track) => pc.addTrack(track, stream));
      appendLog('Microphone access granted.', 'system');
    }).catch(err => {
      appendLog(`Failed to access microphone: ${err}`, 'system');
    });

    micPromiseRef.current = micPromise;
    await micPromise;
  }, [appendLog, handleControlMessage]);

  const connectToServer = useCallback(() => {
    if (wsRef.current) {
      if (
        wsRef.current.readyState === WebSocket.CONNECTING ||
        wsRef.current.readyState === WebSocket.OPEN
      ) {
        return;
      }
      wsRef.current.onopen = null;
      wsRef.current.onmessage = null;
      wsRef.current.onerror = null;
      wsRef.current.onclose = null;
      wsRef.current.close();
      wsRef.current = null;
    }

    const ws = new WebSocket(wsUrl);
    wsRef.current = ws;

    ws.onopen = () => {
      setIsConnected(true);
      appendLog('WebSocket connected. Waiting for connection target.', 'system');
    };

    ws.onerror = () => {
      appendLog('WebSocket connection error.', 'system');
    };

    ws.onmessage = async (event) => {
      try {
        const rawPacket = JSON.parse(event.data);

        const apiParsed = ApiResponsePacketSchema.safeParse(rawPacket);
        if (apiParsed.success && apiParsed.data.type === 'api_response') {
          const { action, status } = apiParsed.data;
          
          if (action === 'match') {
            setIsInCall(true);
            isInCallRef.current = true;
            appendLog(`Partner matched! Status: ${status}. Waiting for WebRTC initialization...`, 'system');
            await initCall();
          } else if (action === 'disconnect') {
            cleanupCall();
            appendLog(`Call disconnected by server. Status: ${status}.`, 'system');
          }
          return;
        }

        const sdpParsed = SdpPacketSchema.safeParse(rawPacket);
        if (sdpParsed.success) {
          appendLog('Received WebRTC offer, generating answer...', 'system');
          
          await initCall();

          const pc = pcRef.current;
          if (!pc) {
            appendLog('PeerConnection not available to handle offer.', 'system');
            return;
          }
          
          await pc.setRemoteDescription(new RTCSessionDescription({ type: 'offer', sdp: sdpParsed.data.sdp }));
          
          while (iceCandidateQueueRef.current.length > 0) {
            const candidate = iceCandidateQueueRef.current.shift();
            if (candidate) {
              await pc.addIceCandidate(new RTCIceCandidate(candidate));
            }
          }

          const answer = await pc.createAnswer();

          if (answer.sdp) {
            answer.sdp = answer.sdp.replace(
              /(a=fmtp:\d+)(.*?)(?:\r\n|$)/,
              (_match, prefix, params) => {
                let p = params;
                const setParam = (key: string, value: string) => {
                  const regex = new RegExp(`;?${key}=\\w+`, 'g');
                  p = p.replace(regex, '');
                  p += `;${key}=${value}`;
                };
                setParam('cbr', '1');
                setParam('maxaveragebitrate', '64000');
                setParam('ptime', '20');
                setParam('minptime', '20');
                setParam('maxptime', '20');
                setParam('usedtx', '0');
                setParam('stereo', '0');
                setParam('sprop-stereo', '0');
                setParam('maxplaybackrate', '16000');
                setParam('sprop-maxcapturerate', '16000');
                return `${prefix}${p}\r\n`;
              }
            );

            if (!answer.sdp.includes('a=ptime:')) {
              answer.sdp = answer.sdp.replace(
                /(m=audio[^\r\n]*\r\n)/,
                '$1a=ptime:20\r\na=maxptime:20\r\n'
              );
            }
          }

          await pc.setLocalDescription(answer);

          const senders = pc.getSenders();
          for (const sender of senders) {
            if (sender.track?.kind === 'audio') {
              const params = sender.getParameters();
              if (params.encodings && params.encodings.length > 0) {
                params.encodings[0].maxBitrate = 64000;
                sender.setParameters(params).catch(() => {});
              }
            }
          }
          
          ws.send(JSON.stringify({ 
            session_id: sessionIdRef.current,
            sdp: answer.sdp 
          }));
          return;
        }
        
        const iceParsed = IcePacketSchema.safeParse(rawPacket);
        if (iceParsed.success) {
          const candidateData = {
            candidate: iceParsed.data.candidate,
            sdpMid: iceParsed.data.sdpMid ?? null
          };

          if (pcRef.current?.remoteDescription) {
            await pcRef.current.addIceCandidate(new RTCIceCandidate(candidateData));
          } else {
            iceCandidateQueueRef.current.push(candidateData);
          }
          return;
        }
        
        const connParsed = ConnectionPacketSchema.safeParse(rawPacket);
        if (connParsed.success) {
          sessionIdRef.current = connParsed.data.session_id;
          setSessionId(connParsed.data.session_id);
          appendLog(`Received session ID: ${connParsed.data.session_id}`, 'system');
          return;
        }

      } catch (err) {
        appendLog(`Error processing message: ${err}`, 'system');
      }
    };

    ws.onclose = () => {
      setIsConnected(false);
      setIsInCall(false);
      setSessionId('');
      cleanupCall();
      appendLog('WebSocket disconnected.', 'system');
      wsRef.current = null;
    };
  }, [wsUrl, appendLog, initCall, cleanupCall]);

  const connectToPeer = useCallback(async (targetId: string) => {
    if (!isInCall && sessionIdRef.current) {
      appendLog(`Dialing session ID: ${targetId}...`, 'sent');
      try {
        const response = await axios.post(`${apiUrl}/api/call`, {
          session_id: sessionIdRef.current,
          target_session_id: targetId
        });
        
        if (response.data.status !== 'success') {
          appendLog(`Call failed: ${response.data.status || 'unknown error'}`, 'system');
          cleanupCall();
        }
      } catch (err: unknown) {
        if (axios.isAxiosError(err)) {
          appendLog(`Call request failed: ${err.response?.data?.status || err.message}`, 'system');
        } else {
          appendLog(`Call request failed: ${err}`, 'system');
        }
        cleanupCall();
      }
    }
  }, [isInCall, apiUrl, appendLog, cleanupCall]);

  const stopCall = useCallback(async () => {
    if (sessionIdRef.current) {
      try {
        await axios.post(`${apiUrl}/api/end_call`, { 
          session_id: sessionIdRef.current 
        });
      } catch (err: unknown) {
        if (axios.isAxiosError(err)) {
          appendLog(`Failed to send end call request: ${err.response?.data?.status || err.message}`, 'system');
        } else {
          appendLog(`Failed to send end call request: ${err}`, 'system');
        }
      }
    }
    cleanupCall();
    appendLog('Microphone access released and call ended.', 'system');
  }, [apiUrl, appendLog, cleanupCall]);

  return { messages, isConnected, sessionId, isInCall, isPttActive, effects, connectToServer, stopCall, connectToPeer };
};