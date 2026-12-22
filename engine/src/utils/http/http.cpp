#include <limen/utils/http/http.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/io/file.h>
#if LIMEN_USE_CURL
#include <curl/curl.h>
#endif

namespace {
	bool vfs_exists( pod::Mount& mount, const limen::stl::string& p ) {
		limen::stl::string url = mount.prefix + p;
		limen::Http http = limen::http::head(url);
		return ( http.code >= 200 && http.code < 300 );
	}
	size_t vfs_size( pod::Mount& mount, const limen::stl::string& p ) {
		limen::stl::string url = mount.prefix + p;
		limen::Http http = limen::http::head(url);
		return http.contentLength;
	}
	size_t vfs_mtime( pod::Mount& mount, const limen::stl::string& p ) {
		limen::stl::string url = mount.prefix + p;
		limen::Http http = limen::http::head(url);
		return http.mtime;
	}
	bool vfs_read( pod::Mount& mount, const limen::stl::string& p, limen::stl::vector<uint8_t>& buffer ) {
		limen::stl::string url = mount.prefix + p;

		limen::Http http = limen::http::get(url);
		if ( http.code < 200 || http.code >= 300 ) {
			LIMEN_MSG_ERROR("HTTP Error {} on GET {}", http.code, url);
			return false;
		}

		buffer.assign(http.response.begin(), http.response.end());
		return true;
	}
	size_t vfs_write( pod::Mount& mount, const limen::stl::string& p, const void* buffer, size_t size ) {
		limen::stl::string url = mount.prefix + p;
		limen::Http http = limen::http::post(url, buffer, size);

		if ( http.code < 200 || http.code >= 300 ) {
			LIMEN_MSG_ERROR("HTTP Error {} on POST {}", http.code, url);
			return 0;
		}
		return size;
	}
}

namespace impl {
	pod::Mount createHttpMount( const limen::stl::string& uri, int priority ) {
		limen::stl::string prefix;
		limen::stl::string path;
		limen::io::splitUri( uri, prefix, path );

		return pod::Mount{
			.prefix = prefix,
			.path = path,
			.priority = priority,
			.exists = ::vfs_exists,
			.size = ::vfs_size,
			.mtime = ::vfs_mtime,
			.read = ::vfs_read,
			.write = ::vfs_write,
		};
	}
}

namespace {
	size_t writeFunction( void *ptr, size_t size, size_t nmemb, limen::stl::string* data ) {
		data->append((char*) ptr, size * nmemb);
		return size * nmemb;
	}

	limen::Http cURL( const limen::stl::string& url, const limen::stl::string& method = "GET", const void* data = nullptr, size_t size = 0 ) {
		limen::Http http;
	#if LIMEN_USE_CURL
		auto curl = curl_easy_init();
		if ( !curl ) return http;

		curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
		curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 1L);
		curl_easy_setopt(curl, CURLOPT_USERAGENT, "curl/7.42.0");
		curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 50L);
		curl_easy_setopt(curl, CURLOPT_TCP_KEEPALIVE, 1L);
		curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
		curl_easy_setopt(curl, CURLOPT_FILETIME, 1L);

		if ( method == "HEAD" ) {
			curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
		} else {
			curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeFunction);
			curl_easy_setopt(curl, CURLOPT_WRITEDATA, &http.response);
		}

		if ( method == "POST" ) {
			curl_easy_setopt(curl, CURLOPT_POST, 1L);
			if (data) curl_easy_setopt(curl, CURLOPT_POSTFIELDS, data);
			curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long) size);
		}

		curl_easy_setopt(curl, CURLOPT_HEADERDATA, &http.header);

		curl_easy_perform(curl);

		curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http.code);
		curl_easy_getinfo(curl, CURLINFO_TOTAL_TIME, &http.elapsed);
		curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &http.effective);

		double cl;
		if (curl_easy_getinfo(curl, CURLINFO_CONTENT_LENGTH_DOWNLOAD, &cl) == CURLE_OK && cl >= 0.0) {
			http.contentLength = (size_t)cl;
		} else {
			http.contentLength = 0;
		}

		long filetime = -1;
		if (curl_easy_getinfo(curl, CURLINFO_FILETIME, &filetime) == CURLE_OK && filetime >= 0) {
			http.mtime = (size_t)filetime;
		} else {
			http.mtime = 0;
		}

		curl_easy_cleanup(curl);
	#endif
		return http;
	}
}

limen::Http limen::http::get( const limen::stl::string& url ) {
	return ::cURL( url, "GET" );
}

limen::Http limen::http::head( const limen::stl::string& url ) {
	return ::cURL( url, "HEAD" );
}

limen::Http limen::http::post( const limen::stl::string& url, const void* data, size_t size ) {
	return ::cURL( url, "POST", data, size );
}

LIMEN_VFS_MOUNT_CPP( impl::createHttpMount, "https://", -10 );
LIMEN_VFS_MOUNT_CPP( impl::createHttpMount, "http://", -10 );