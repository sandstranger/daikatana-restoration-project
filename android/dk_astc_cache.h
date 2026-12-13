/*
 * dk_astc_cache.h -- the ASTC texture cache of the OpenGL ES 3.2 path (dk_astc.cpp): the compressed textures kept in
 * RAM (LRU) and on disk (<folder>/<hash>.cache, written by a thread of its own, the least recently used fifth evicted
 * over the limit). The same cache as Classic-RBDOOM-3-BFG's idTextureCache, Arx Libertatis' TextureCache and Doom
 * 64's. In libdk_platform.so, which is never unloaded (its writer thread outlives every vid_restart). Android only.
 */
#pragma once
#ifdef DK_ASTC

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <list>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

struct RamCacheEntry {
	uint64_t hash;
	uint8_t* blobData;			// from the BufferPool
	size_t blobSize;
	uint32_t width;
	uint32_t height;
	uint32_t format;
	uint64_t lastAccessTime;
	size_t size;
};

struct CacheEntry {
	uint64_t hash;
	std::string filename;
	uint64_t lastAccessTime;
	uint64_t size;
};

struct CacheWriteJob {
	std::string cachePath;
	std::string tempPath;
	uint8_t* blobData;			// from the BufferPool
	size_t blobSize;
	uint64_t hash;
	uint32_t width;
	uint32_t height;
	uint32_t mipCount;
	uint32_t format;
	uint64_t timestamp;
};

/*
The one instance is never destroyed: exit() runs no destructor of it, nor of the buffer pool, while the writer thread
may still use them (the engines leave through exit(), see Classic-RBDOOM-3-BFG's idTextureCache). Every member is
under its lock; the files are read and written with stdio.
*/
class AstcTextureCache {
public:
	static AstcTextureCache& Instance();

	// (the disk cache's sizes are 64 bit: size_t is 32 bits on armv7)
	void Init(const char* cacheDir, uint64_t maxSizeBytes = 512ULL * 1024ULL * 1024ULL);
	bool Initialized() const { return m_initialized.load(); }

	// The texture of a hash (dk_astc.cpp: the texels, their size, the levels, the GL format, the encoder's revision)
	// from the disk cache
	bool TryGetCached(uint64_t hash, int width, int height, int format, int mipCount,
		std::vector<uint8_t>& outBuffer, size_t* outSize);
	void SaveToCacheAsync(uint64_t hash, int width, int height, int format, int mipCount,
		const void* blobData, size_t blobSize);

	// waits for the writes queued so far; returns at once when no writer runs
	void Flush();

	bool TryGetFromRamCache(uint64_t hash, std::vector<uint8_t>& outBuffer, size_t* outSize);
	// whether the RAM cache has the texture; it becomes the most recently used one (a level's precache)
	bool TouchRamCache(uint64_t hash);
	void SaveToRamCache(uint64_t hash, const void* blobData, size_t blobSize,
		uint32_t width, uint32_t height, uint32_t format);
	size_t GetRamCacheSize() const { return m_ramCacheCurrentSize; }
	void ClearRamCache();
	// ClearRamCache for a low memory handler: returns false at once when the cache is in use
	bool TryClearRamCache();

private:
	AstcTextureCache() = default;
	~AstcTextureCache() = default;	// (never called, see above)

	std::string GetCachePath(uint64_t hash);

	// the queue's lock held: room for a write of 'bytes' (the producer waits for the writer instead of dropping it)
	bool WaitForQueueRoom(std::unique_lock<std::mutex>& lock, size_t bytes);
	void WorkerThreadFunc();
	void ProcessJob(const CacheWriteJob& job);
	void EvictIfNeeded();
	void EvictRamCacheIfNeeded();

	std::string m_cacheDir;
	uint64_t m_maxSizeBytes = 0;
	uint64_t m_currentSizeBytes = 0;
	std::unordered_map<std::string, CacheEntry> m_entries;
	std::mutex m_indexMutex;
	std::atomic<bool> m_initialized{false};

	std::mutex m_queueMutex;
	std::condition_variable m_queueCV;
	std::condition_variable m_queueSpaceCV;		// the writer took a job: room in the queue, or no more pending
	std::queue<CacheWriteJob> m_jobQueue;
	std::thread m_workerThread;
	bool m_workerRunning = false;				// (m_queueMutex)
	size_t m_queuedBytes = 0;					// the texture data of the queued and running writes (m_queueMutex)
	uint64_t m_jobsQueued = 0;					// every write queued, and done (m_queueMutex): Flush's tickets
	uint64_t m_jobsDone = 0;
	// (a 32 bit process: 16 MB of queued copies at most)
	static constexpr size_t MAX_QUEUED_BYTES = sizeof(void*) == 4 ? 16 * 1024 * 1024 : 64 * 1024 * 1024;

	std::unordered_map<uint64_t, std::list<RamCacheEntry>::iterator> m_ramCacheIndex;
	std::list<RamCacheEntry> m_ramCacheList;
	std::mutex m_ramCacheMutex;
	// It spares reading the disk cache again when the renderer loads a texture anew (a new level, vid_restart). A 32
	// bit process: the textures on the GPU and the disk cache matter more than a RAM copy.
	size_t m_ramCacheMaxSize = sizeof(void*) == 4 ? 16 * 1024 * 1024 : 200 * 1024 * 1024;
	size_t m_ramCacheCurrentSize = 0;
};

#endif  // DK_ASTC
