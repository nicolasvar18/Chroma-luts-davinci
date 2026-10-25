#ifndef _CHROMA_MINI_CL_H_
#define _CHROMA_MINI_CL_H_

// Minimal OpenCL 1.2 declarations + runtime loader so the plugin never links
// against an OpenCL SDK (the library is loaded with dlopen/LoadLibrary at run time).
#include <cstddef>
#include <cstdint>

namespace Chroma {
namespace cl {

typedef std::int32_t  cl_int;
typedef std::uint32_t cl_uint;
typedef std::uint64_t cl_ulong;
typedef cl_ulong      cl_bitfield;
typedef cl_bitfield   cl_mem_flags;
typedef cl_uint       cl_bool;
typedef cl_uint       cl_command_queue_info;
typedef cl_uint       cl_program_build_info;
typedef cl_uint       cl_context_info;
typedef struct _cl_platform_id*   cl_platform_id;
typedef struct _cl_device_id*     cl_device_id;
typedef struct _cl_context*       cl_context;
typedef struct _cl_command_queue* cl_command_queue;
typedef struct _cl_mem*           cl_mem;
typedef struct _cl_program*       cl_program;
typedef struct _cl_kernel*        cl_kernel;
typedef struct _cl_event*         cl_event;

enum : cl_int { CL_SUCCESS = 0 };
enum : cl_uint { CL_TRUE = 1, CL_FALSE = 0 };
enum : cl_uint { CL_QUEUE_CONTEXT = 0x1090, CL_QUEUE_DEVICE = 0x1091 };
enum : cl_uint { CL_PROGRAM_BUILD_LOG = 0x1183 };
enum : cl_uint { CL_CONTEXT_DEVICES = 0x1081 };
static const cl_ulong CL_DEVICE_TYPE_GPU = (1 << 2);
static const cl_ulong CL_DEVICE_TYPE_ALL = 0xFFFFFFFF;
static const cl_mem_flags CL_MEM_READ_WRITE = (1 << 0);
static const cl_mem_flags CL_MEM_READ_ONLY = (1 << 2);
static const cl_mem_flags CL_MEM_COPY_HOST_PTR = (1 << 5);

#if defined(_WIN32)
#define CHROMA_CL_API __stdcall
#else
#define CHROMA_CL_API
#endif

struct Api {
    cl_int (CHROMA_CL_API *clGetCommandQueueInfo)(cl_command_queue, cl_command_queue_info, size_t, void*, size_t*) = nullptr;
    cl_int (CHROMA_CL_API *clGetContextInfo)(cl_context, cl_context_info, size_t, void*, size_t*) = nullptr;
    cl_program (CHROMA_CL_API *clCreateProgramWithSource)(cl_context, cl_uint, const char**, const size_t*, cl_int*) = nullptr;
    cl_int (CHROMA_CL_API *clBuildProgram)(cl_program, cl_uint, const cl_device_id*, const char*, void (CHROMA_CL_API *)(cl_program, void*), void*) = nullptr;
    cl_int (CHROMA_CL_API *clGetProgramBuildInfo)(cl_program, cl_device_id, cl_program_build_info, size_t, void*, size_t*) = nullptr;
    cl_kernel (CHROMA_CL_API *clCreateKernel)(cl_program, const char*, cl_int*) = nullptr;
    cl_int (CHROMA_CL_API *clSetKernelArg)(cl_kernel, cl_uint, size_t, const void*) = nullptr;
    cl_int (CHROMA_CL_API *clEnqueueNDRangeKernel)(cl_command_queue, cl_kernel, cl_uint, const size_t*, const size_t*, const size_t*, cl_uint, const cl_event*, cl_event*) = nullptr;
    cl_mem (CHROMA_CL_API *clCreateBuffer)(cl_context, cl_mem_flags, size_t, void*, cl_int*) = nullptr;
    cl_int (CHROMA_CL_API *clReleaseMemObject)(cl_mem) = nullptr;
    cl_int (CHROMA_CL_API *clReleaseKernel)(cl_kernel) = nullptr;
    cl_int (CHROMA_CL_API *clReleaseProgram)(cl_program) = nullptr;
    cl_int (CHROMA_CL_API *clFinish)(cl_command_queue) = nullptr;
    cl_int (CHROMA_CL_API *clRetainContext)(cl_context) = nullptr;
    // Only needed by the test tool (creating our own context/queue)
    cl_int (CHROMA_CL_API *clGetPlatformIDs)(cl_uint, cl_platform_id*, cl_uint*) = nullptr;
    cl_int (CHROMA_CL_API *clGetDeviceIDs)(cl_platform_id, cl_ulong, cl_uint, cl_device_id*, cl_uint*) = nullptr;
    cl_context (CHROMA_CL_API *clCreateContext)(const void*, cl_uint, const cl_device_id*, void*, void*, cl_int*) = nullptr;
    cl_command_queue (CHROMA_CL_API *clCreateCommandQueue)(cl_context, cl_device_id, cl_ulong, cl_int*) = nullptr;
    cl_int (CHROMA_CL_API *clEnqueueReadBuffer)(cl_command_queue, cl_mem, cl_bool, size_t, size_t, void*, cl_uint, const cl_event*, cl_event*) = nullptr;
    cl_int (CHROMA_CL_API *clReleaseCommandQueue)(cl_command_queue) = nullptr;
    cl_int (CHROMA_CL_API *clReleaseContext)(cl_context) = nullptr;
    bool loaded = false;
};

// Loads the OpenCL runtime once; returns nullptr when it is not present.
const Api* LoadApi();

} // namespace cl
} // namespace Chroma

#endif
