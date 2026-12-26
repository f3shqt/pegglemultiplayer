#pragma once

namespace pvp {

// Both background picture readers reserve the result slot on the drawing
// thread. A failed read must still report the job number so it cannot leave
// the drawing thread waiting. Move the original name even on failure.
// The caller splices the same list node onto the completed queue.
template <class Job, class Result> struct PictureRequest {
    Job job;
    Result result;

    template <class Decode> void Read(Decode decode) noexcept {
        try { decode(job, result); }
        catch (...) {
            result = Result{};
            result.problem = "not enough memory";
        }
        result.id = job.id;
        result.name.swap(job.name);
        job = Job{}; // release the original pixels before waiting for another file
    }
};

} // namespace pvp
