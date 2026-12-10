"""Windows byte-mode pipe transport, with cancellable overlapped I/O deadlines."""
import ctypes
from ctypes import wintypes as w

k = ctypes.WinDLL("kernel32", use_last_error=True)
ULONG_PTR = ctypes.c_size_t


class OVERLAPPED(ctypes.Structure):
    _fields_ = [("Internal", ULONG_PTR), ("InternalHigh", ULONG_PTR),
                ("Offset", w.DWORD), ("OffsetHigh", w.DWORD), ("hEvent", w.HANDLE)]


k.CreateFileW.argtypes = [w.LPCWSTR, w.DWORD, w.DWORD, w.LPVOID, w.DWORD, w.DWORD, w.HANDLE]
k.CreateFileW.restype = w.HANDLE
k.CreateEventW.argtypes = [w.LPVOID, w.BOOL, w.BOOL, w.LPCWSTR]
k.CreateEventW.restype = w.HANDLE
for name in ("ReadFile", "WriteFile"):
    getattr(k, name).argtypes = [w.HANDLE, w.LPVOID, w.DWORD, ctypes.POINTER(w.DWORD), ctypes.POINTER(OVERLAPPED)]
    getattr(k, name).restype = w.BOOL
k.WaitForSingleObject.argtypes = [w.HANDLE, w.DWORD]
k.WaitForSingleObject.restype = w.DWORD
k.GetOverlappedResult.argtypes = [w.HANDLE, ctypes.POINTER(OVERLAPPED), ctypes.POINTER(w.DWORD), w.BOOL]
k.GetOverlappedResult.restype = w.BOOL
k.CancelIoEx.argtypes = [w.HANDLE, ctypes.POINTER(OVERLAPPED)]
k.CloseHandle.argtypes = [w.HANDLE]


class Pipe:
    def __init__(self, endpoint: str, timeout: float):
        self.timeout = max(1, int(timeout * 1000))
        if not endpoint.startswith("\\\\.\\pipe\\"):
            endpoint = "\\\\.\\pipe\\" + endpoint
        self.handle = k.CreateFileW(endpoint, 0xC0000000, 0, None, 3, 0x40000000, None)
        if self.handle == w.HANDLE(-1).value:
            self.handle = None
            raise ctypes.WinError(ctypes.get_last_error())

    def close(self):
        if self.handle:
            k.CloseHandle(self.handle)
            self.handle = None

    def _io(self, buffer, size, writing):
        if not self.handle:
            raise ConnectionError("Pipe is closed")
        ov = OVERLAPPED()
        ov.hEvent = k.CreateEventW(None, True, False, None)
        if not ov.hEvent:
            raise ctypes.WinError(ctypes.get_last_error())
        count = w.DWORD()
        try:
            ok = (k.WriteFile if writing else k.ReadFile)(self.handle, buffer, size, ctypes.byref(count), ctypes.byref(ov))
            if not ok:
                error = ctypes.get_last_error()
                if error != 997:  # ERROR_IO_PENDING
                    raise ctypes.WinError(error)
                if k.WaitForSingleObject(ov.hEvent, self.timeout) != 0:
                    k.CancelIoEx(self.handle, ctypes.byref(ov))
                    k.GetOverlappedResult(self.handle, ctypes.byref(ov), ctypes.byref(count), True)
                    raise TimeoutError("Native pipe request timed out")
                if not k.GetOverlappedResult(self.handle, ctypes.byref(ov), ctypes.byref(count), False):
                    raise ctypes.WinError(ctypes.get_last_error())
            return count.value
        finally:
            k.CloseHandle(ov.hEvent)

    def recv(self, count):
        buffer = ctypes.create_string_buffer(count)
        # Read before taking `raw`: it copies the buffer, so reading inside the slice returned zeros.
        received = self._io(buffer, count, False)
        return buffer.raw[:received]

    def sendall(self, data):
        offset = 0
        while offset < len(data):
            buffer = ctypes.create_string_buffer(data[offset:])
            count = self._io(buffer, len(data) - offset, True)
            if not count:
                raise ConnectionError("Native pipe closed while writing")
            offset += count
