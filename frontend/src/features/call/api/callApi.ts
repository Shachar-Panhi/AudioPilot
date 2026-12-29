import axios from 'axios';
import { CreateRoomResponseSchema } from '../../../types';

// returns the room's ID
export const requestCreateRoom = async (apiUrl: string, sessionId: string): Promise<string> => {
  const response = await axios.post<unknown>(`${apiUrl}/api/create_room`, { session_id: sessionId });
  return CreateRoomResponseSchema.parse(response.data).room_id;
};

export const requestJoinRoom = async (apiUrl: string, sessionId: string, roomId: string): Promise<void> => {
  await axios.post(`${apiUrl}/api/join_room`, { session_id: sessionId, room_id: roomId });
};

export const requestEndCall = async (apiUrl: string, sessionId: string): Promise<void> => {
  await axios.post(`${apiUrl}/api/end_call`, { session_id: sessionId });
};

// the statuses a user can run into, from backend/src/call/RoomManager.hpp
const STATUS_TEXTS: Record<string, string> = {
  room_not_found: "This link doesn't work anymore. Ask for a new one.",
  room_expired: 'This link has expired. Ask for a new one.',
  room_full: 'This room already has two people in it.',
  already_in_room: "You're already in a room. Refresh the page to start over.",
};

const statusOf = (err: unknown): string | undefined =>
  axios.isAxiosError<{ status?: string }>(err) ? err.response?.data?.status : undefined;

// failure is what to say before a status without its own text
export const describeHttpError = (err: unknown, failure: string): string => {
  const status = statusOf(err);
  if (status && STATUS_TEXTS[status]) return STATUS_TEXTS[status];
  return `${failure}: ${status || (err instanceof Error ? err.message : String(err))}`;
};

// false if trying again could still work, like after a network error
export const isDeadLink = (err: unknown): boolean => ['room_not_found', 'room_expired', 'room_full'].includes(statusOf(err) ?? '');
