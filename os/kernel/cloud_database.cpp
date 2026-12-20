#include "cloud_database.h"
#include <algorithm>
#include <cstring>
#include <new>
#include <utility>
#include "engine/service_ops.h"

namespace arclet::cloud_database {
static_assert(sizeof(ArcDatabaseRequest) <= ARC_LOCAL_MAX);
static_assert(sizeof(ArcDatabaseResult) <= ARC_LOCAL_MAX);

namespace {
// A malformed game request can't make a C string read beyond its wire field.
template <size_t N> bool validLabel(const char (&value)[N]) {
  const auto *const end = static_cast<const char *>(memchr(value, 0, N));
  return end && label({value, size_t(end - value)});
}
}

void Queue::cancel() {
  ++generation_;
  if (phase_ == Phase::Busy || phase_ == Phase::Draining) phase_ = Phase::Draining;
  else phase_ = Phase::Idle;
  payload_.reset();
  stage_.reset();
  request_ = {};
  result_ = {};
  offset_ = 0;
  status_ = 0;
}

void Queue::start(const Scope &scope, OpenStage open) {
  cancel();
  open_ = open;
  scope_ = scope;
  ++launch_;
}

void Queue::stop() {
  cancel();
  scope_ = {};
  ++launch_;
}

bool Queue::current(const Work &work) const {
  return scope_.active() && generation_ == work.generation && phase_ == Phase::Busy;
}

int32_t Queue::begin(ArcLocal &msg, bool online, bool files) {
  if (phase_ != Phase::Idle) return ARC_DATABASE_BUSY;
  if (!online) return ARC_DATABASE_OFFLINE;
  if (msg.size != sizeof(ArcDatabaseRequest)) return ARC_DATABASE_INVALID;
  ArcDatabaseRequest req{};
  memcpy(&req, msg.data, sizeof req);
  const uint32_t length = payloadSize(req);
  if (!validLabel(req.collection) || !validLabel(req.key) ||
      (req.reserved && (!files || req.method == ARC_DATABASE_DELETE)) ||
      length > (req.reserved ? kFileLimit : uint32_t(ARC_DATABASE_MAX_JSON)) || req.schema > INT32_MAX || req.revision > INT64_MAX ||
      req.method < ARC_DATABASE_GET || req.method > ARC_DATABASE_DELETE)
    return ARC_DATABASE_INVALID;
  if ((req.method == ARC_DATABASE_GET && (length || req.schema || req.revision)) ||
      (req.method == ARC_DATABASE_PUT && (length < (files ? 1 : 2) || !req.schema)) ||
      (req.method == ARC_DATABASE_DELETE && (req.length || !req.schema || !req.revision)))
    return ARC_DATABASE_INVALID;
  if (length > ARC_DATABASE_MAX_JSON) {
    if (!open_ || !(stage_ = open_(length))) return ARC_DATABASE_NO_MEMORY;
  } else if (length) {
    payload_.reset(new(std::nothrow) char[req.length]);
    if (!payload_) return ARC_DATABASE_NO_MEMORY;
  }
  request_ = req;
  files_ = files;
  offset_ = 0;
  phase_ = length ? Phase::Writing : Phase::Queued;
  return 0;
}

int32_t Queue::call(int32_t op, uint32_t arg, ArcLocal &msg, bool online) {
  const bool files = op >= ARC_OP_FILES_BEGIN && op <= ARC_OP_FILES_CANCEL;
  if (!available(files)) return ARC_DATABASE_UNAVAILABLE;
  if (files) op = ARC_OP_DATABASE_BEGIN + (op - ARC_OP_FILES_BEGIN);
  if (op != ARC_OP_DATABASE_BEGIN && phase_ != Phase::Idle && files != files_) return ARC_DATABASE_INVALID;
  switch (op) {
    case ARC_OP_DATABASE_BEGIN:
      return arg == 0 ? begin(msg, online, files) : ARC_DATABASE_INVALID;
    case ARC_OP_DATABASE_WRITE: {
      if (phase_ != Phase::Writing) return ARC_DATABASE_INVALID;
      const uint16_t n = msg.size;
      if (!n || n > ARC_LOCAL_MAX || arg != offset_ || uint32_t(offset_) + n > payloadSize(request_))
        return ARC_DATABASE_INVALID;
      if (!online) {
        cancel();
        return ARC_DATABASE_OFFLINE;
      }
      if (stage_) {
        if (fwrite(msg.data,1,n,stage_.get()) != n) { cancel(); return ARC_DATABASE_NO_MEMORY; }
      } else memcpy(payload_.get() + offset_, msg.data, n);
      offset_ += n;
      if (offset_ == payloadSize(request_)) phase_ = Phase::Queued;
      return 0;
    }
    case ARC_OP_DATABASE_POLL: {
      if (arg) return ARC_DATABASE_INVALID;
      if (phase_ == Phase::Writing || phase_ == Phase::Queued || phase_ == Phase::Busy) return 0;
      if (phase_ != Phase::Done) return ARC_DATABASE_INVALID;
      const auto status = status_;
      if (status == 200 || status == 204) {
        msg.size = uint8_t(sizeof result_);
        memcpy(msg.data, &result_, sizeof result_);
      } else msg.size = 0;
      if (status == 200 && receivedSize(result_)) {
        offset_ = 0;
        phase_ = Phase::Reading;
      } else cancel();
      return status;
    }
    case ARC_OP_DATABASE_READ: {
      if (phase_ != Phase::Reading || !msg.size || msg.size > ARC_LOCAL_MAX || arg != offset_)
        return ARC_DATABASE_INVALID;
      const auto n = std::min<uint32_t>(msg.size, receivedSize(result_) - offset_);
      if (stage_) {
        if (fread(msg.data,1,n,stage_.get()) != n) { cancel(); return ARC_DATABASE_PROTOCOL; }
      } else memcpy(msg.data, payload_.get() + offset_, n);
      offset_ += n;
      msg.size = uint8_t(n);
      if (offset_ == receivedSize(result_)) cancel();
      return n;
    }
    case ARC_OP_DATABASE_CANCEL:
      if (arg) return ARC_DATABASE_INVALID;
      cancel();
      return 0;
    default:
      return ARC_DATABASE_INVALID;
  }
}

// Method zero is reserved for a kernel-only lease check. The game ABI
// rejects it in begin(), and no collection is accessed during this step.
bool Queue::preflight() {
  if (!tracing() || scope_.job || scope_.allowDatabase == scope_.allowFiles || phase_ != Phase::Idle) return false;
  request_ = {};
  files_ = scope_.allowFiles;
  phase_ = Phase::Queued;
  return true;
}

bool Queue::take(Work &work) {
  if (phase_ != Phase::Queued || !scope_.active()) return false;
  work.scope = scope_;
  work.files = files_;
  work.request = request_;
  work.generation = generation_;
  work.launch = launch_;
  work.payload = std::move(payload_);
  work.open = open_;
  work.stage = std::move(stage_);
  phase_ = Phase::Busy;
  return true;
}

void Queue::finish(Work &work, int32_t status, ArcDatabaseResult response) {
  if (!current(work)) {
    work.stage.reset();
    if (phase_ == Phase::Draining) phase_ = Phase::Idle;
    return;
  }
  if (work.request.method == 0) {
    status_ = status == 200 ? ARC_DATABASE_PROTOCOL : status;
    result_ = {};
    phase_ = Phase::Done;
    return;
  }
  const bool deleted = status == 204 && work.request.method == ARC_DATABASE_DELETE;
  if ((status == 200 || status == 204) &&
      ((!deleted && (!response.revision || !response.schema)) || (status == 200 &&
        (!receivedSize(response) || (work.stage ?
          (!work.files || !work.request.reserved || receivedSize(response) > kFileLimit) :
          (!work.payload || receivedSize(response) > ARC_DATABASE_MAX_JSON)))) ||
        (status == 204 && receivedSize(response)))) status = ARC_DATABASE_PROTOCOL;
  if (deleted) response = {};  // the server returns no post-delete revision
  status_ = status;
  result_ = response;
  if (status == 200) stage_ = std::move(work.stage);
  else work.stage.reset();
  payload_ = status == 200 ? std::move(work.payload) : nullptr;
  phase_ = Phase::Done;
}
}
